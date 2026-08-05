#include "VideoPreviewLoader.h"

#include <QFileInfo>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/error.h>
#include <libswscale/swscale.h>
}

#include <cmath>

namespace {

QString ffmpegError(int error) {
  char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
  av_strerror(error, buffer, sizeof(buffer));
  return QString::fromUtf8(buffer);
}

int displayQuarterTurnsClockwise(const AVStream* stream) {
  if (!stream || !stream->codecpar) return 0;
  for (int i = 0; i < stream->codecpar->nb_coded_side_data; ++i) {
    const AVPacketSideData& data = stream->codecpar->coded_side_data[i];
    if (data.type != AV_PKT_DATA_DISPLAYMATRIX || data.size < 9 * sizeof(int32_t))
      continue;
    const double counterClockwise = av_display_rotation_get(
        reinterpret_cast<const int32_t*>(data.data));
    if (std::isnan(counterClockwise)) return 0;
    int turns = static_cast<int>(std::lround(-counterClockwise / 90.0)) % 4;
    return turns < 0 ? turns + 4 : turns;
  }
  return 0;
}

void rotatePlane(const QByteArray& source, int sourceStride,
                 int sourceWidth, int sourceHeight, QByteArray* destination,
                 int destinationStride, int turnsClockwise) {
  const auto* input = reinterpret_cast<const unsigned char*>(source.constData());
  auto* output = reinterpret_cast<unsigned char*>(destination->data());
  for (int y = 0; y < sourceHeight; ++y) {
    for (int x = 0; x < sourceWidth; ++x) {
      int destinationX = x;
      int destinationY = y;
      if (turnsClockwise == 1) {
        destinationX = sourceHeight - 1 - y;
        destinationY = x;
      } else if (turnsClockwise == 2) {
        destinationX = sourceWidth - 1 - x;
        destinationY = sourceHeight - 1 - y;
      } else if (turnsClockwise == 3) {
        destinationX = y;
        destinationY = sourceWidth - 1 - x;
      }
      output[destinationY * destinationStride + destinationX] =
          input[y * sourceStride + x];
    }
  }
}

VideoFramePtr rotateFrame(const std::shared_ptr<VideoFrame>& source,
                          int turnsClockwise) {
  if (turnsClockwise == 0) return std::const_pointer_cast<const VideoFrame>(source);
  const bool swapsDimensions = turnsClockwise % 2 != 0;
  const int width = swapsDimensions ? source->size.height() : source->size.width();
  const int height = swapsDimensions ? source->size.width() : source->size.height();
  const unsigned pitches[] = {static_cast<unsigned>(width),
                              static_cast<unsigned>(width / 2),
                              static_cast<unsigned>(width / 2)};
  const unsigned lines[] = {static_cast<unsigned>(height),
                            static_cast<unsigned>(height / 2),
                            static_cast<unsigned>(height / 2)};
  auto destination = std::make_shared<VideoFrame>();
  destination->allocate(width, height, pitches, lines);
  for (int plane = 0; plane < 3; ++plane) {
    const int divisor = plane == 0 ? 1 : 2;
    rotatePlane(source->planes[plane], static_cast<int>(source->pitches[plane]),
                source->size.width() / divisor, source->size.height() / divisor,
                &destination->planes[plane], static_cast<int>(destination->pitches[plane]),
                turnsClockwise);
  }
  return std::const_pointer_cast<const VideoFrame>(destination);
}

VideoFramePtr decodeFirstFrame(const QString& path, QString* error) {
  AVFormatContext* format = nullptr;
  AVCodecContext* codec = nullptr;
  AVPacket* packet = nullptr;
  AVFrame* source = nullptr;
  SwsContext* scaler = nullptr;
  auto cleanup = [&] {
    sws_freeContext(scaler);
    av_frame_free(&source);
    av_packet_free(&packet);
    avcodec_free_context(&codec);
    avformat_close_input(&format);
  };

  const QByteArray encodedPath = QFile::encodeName(path);
  int result = avformat_open_input(&format, encodedPath.constData(), nullptr, nullptr);
  if (result < 0) { *error = ffmpegError(result); cleanup(); return {}; }
  result = avformat_find_stream_info(format, nullptr);
  if (result < 0) { *error = ffmpegError(result); cleanup(); return {}; }
  const int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (streamIndex < 0) { *error = QObject::tr("No video stream found"); cleanup(); return {}; }

  const AVStream* stream = format->streams[streamIndex];
  const int quarterTurnsClockwise = displayQuarterTurnsClockwise(stream);
  const AVCodecParameters* parameters = stream->codecpar;
  const AVCodec* decoder = avcodec_find_decoder(parameters->codec_id);
  codec = decoder ? avcodec_alloc_context3(decoder) : nullptr;
  if (!codec || avcodec_parameters_to_context(codec, parameters) < 0 ||
      avcodec_open2(codec, decoder, nullptr) < 0) {
    *error = QObject::tr("Unable to open video decoder"); cleanup(); return {};
  }
  packet = av_packet_alloc();
  source = av_frame_alloc();
  if (!packet || !source) { *error = QObject::tr("Unable to allocate video frame"); cleanup(); return {}; }

  while ((result = av_read_frame(format, packet)) >= 0) {
    if (packet->stream_index != streamIndex) { av_packet_unref(packet); continue; }
    result = avcodec_send_packet(codec, packet);
    av_packet_unref(packet);
    if (result < 0) continue;
    result = avcodec_receive_frame(codec, source);
    if (result == AVERROR(EAGAIN)) continue;
    if (result < 0) break;

    const int width = source->width & ~1;
    const int height = source->height & ~1;
    if (width <= 0 || height <= 0) break;
    scaler = sws_getContext(source->width, source->height,
                            static_cast<AVPixelFormat>(source->format),
                            width, height, AV_PIX_FMT_YUV420P,
                            SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!scaler) break;
    auto frame = std::make_shared<VideoFrame>();
    const unsigned pitches[] = {static_cast<unsigned>(width), static_cast<unsigned>(width / 2),
                                static_cast<unsigned>(width / 2)};
    const unsigned lines[] = {static_cast<unsigned>(height), static_cast<unsigned>(height / 2),
                              static_cast<unsigned>(height / 2)};
    frame->allocate(width, height, pitches, lines);
    uint8_t* output[] = {reinterpret_cast<uint8_t*>(frame->planes[0].data()),
                         reinterpret_cast<uint8_t*>(frame->planes[1].data()),
                         reinterpret_cast<uint8_t*>(frame->planes[2].data())};
    const int outputLines[] = {width, width / 2, width / 2};
    sws_scale(scaler, source->data, source->linesize, 0, source->height, output, outputLines);
    const VideoFramePtr displayFrame = rotateFrame(frame, quarterTurnsClockwise);
    cleanup();
    return displayFrame;
  }
  *error = result < 0 ? ffmpegError(result) : QObject::tr("Unable to decode video frame");
  cleanup();
  return {};
}

}  // namespace

VideoPreviewLoader::VideoPreviewLoader(QObject* parent) : QThread(parent) { start(QThread::LowPriority); }
VideoPreviewLoader::~VideoPreviewLoader() { shutdown(); }

void VideoPreviewLoader::request(const QString& path, quint64 requestId) {
  QMutexLocker lock(&mutex_);
  request_ = {path, requestId};
  hasRequest_ = true;
  pending_.wakeOne();
}

void VideoPreviewLoader::shutdown() {
  { QMutexLocker lock(&mutex_); if (stopping_) return; stopping_ = true; pending_.wakeAll(); }
  wait();
}

void VideoPreviewLoader::run() {
  for (;;) {
    Request request;
    { QMutexLocker lock(&mutex_); while (!stopping_ && !hasRequest_) pending_.wait(&mutex_);
      if (stopping_) return; request = request_; hasRequest_ = false; }
    QString error;
    const VideoFramePtr frame = decodeFirstFrame(request.path, &error);
    if (frame) emit previewReady(request.id, request.path, frame);
    else emit previewFailed(request.id, request.path, error);
  }
}
