#include "VideoPreviewLoader.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/error.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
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

VideoFramePtr decodeFrameAt(const QString& path, qint64 timeMs,
                            const QSize& maximumSize, QString* error) {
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

  // FFmpeg's Windows file APIs expect UTF-8 and perform their own conversion
  // to wide paths. QFile::encodeName() uses the active ANSI code page in Qt 5
  // and therefore cannot open Chinese or other non-ASCII file names.
  const QByteArray encodedPath = path.toUtf8();
  int result = avformat_open_input(&format, encodedPath.constData(), nullptr, nullptr);
  if (result < 0) { *error = ffmpegError(result); cleanup(); return {}; }
  result = avformat_find_stream_info(format, nullptr);
  if (result < 0) { *error = ffmpegError(result); cleanup(); return {}; }
  const int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (streamIndex < 0) { *error = QObject::tr("No video stream found"); cleanup(); return {}; }

  const AVStream* stream = format->streams[streamIndex];
  const int quarterTurnsClockwise = displayQuarterTurnsClockwise(stream);
  const AVCodecParameters* parameters = stream->codecpar;
  // FFmpeg's native AV1 decoder can select VideoToolbox even when the current
  // Mac cannot decode the stream in hardware, then fail with ENOSYS instead of
  // falling back to software. Prefer dav1d whenever the SDK provides it.
  const AVCodec* decoder = parameters->codec_id == AV_CODEC_ID_AV1
                               ? avcodec_find_decoder_by_name("libdav1d")
                               : nullptr;
  if (!decoder) decoder = avcodec_find_decoder(parameters->codec_id);
  if (!decoder) {
    *error = QObject::tr("No decoder available for codec %1")
                 .arg(QString::fromUtf8(avcodec_get_name(parameters->codec_id)));
    cleanup();
    return {};
  }
  codec = avcodec_alloc_context3(decoder);
  if (!codec) {
    *error = QObject::tr("Unable to allocate decoder %1")
                 .arg(QString::fromUtf8(decoder->name));
    cleanup();
    return {};
  }
  result = avcodec_parameters_to_context(codec, parameters);
  if (result < 0) {
    *error = QObject::tr("Unable to configure decoder %1: %2 (%3)")
                 .arg(QString::fromUtf8(decoder->name), ffmpegError(result))
                 .arg(result);
    cleanup();
    return {};
  }
  result = avcodec_open2(codec, decoder, nullptr);
  if (result < 0) {
    *error = QObject::tr("Unable to open decoder %1: %2 (%3)")
                 .arg(QString::fromUtf8(decoder->name), ffmpegError(result))
                 .arg(result);
    cleanup();
    return {};
  }
  packet = av_packet_alloc();
  source = av_frame_alloc();
  if (!packet || !source) { *error = QObject::tr("Unable to allocate video frame"); cleanup(); return {}; }

  timeMs = std::max<qint64>(0, timeMs);
  const int64_t targetTimestamp =
      av_rescale_q(timeMs, AVRational{1, 1000}, stream->time_base) +
      (stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time);
  const int64_t targetThreshold = targetTimestamp -
      av_rescale_q(1, AVRational{1, 1000}, stream->time_base);
  // Timeline thumbnails favor responsiveness over frame-exact seeking. A
  // long GOP may otherwise require decoding seconds of video for every mouse
  // position, and continuously moving the pointer makes every slow result
  // stale before it can be displayed. Full-size paused previews remain exact.
  const bool preciseSeek = maximumSize.isEmpty();
  if (timeMs > 0) {
    result = avformat_seek_file(format, streamIndex, INT64_MIN, targetTimestamp,
                                targetTimestamp, AVSEEK_FLAG_BACKWARD);
    if (result < 0) {
      // Some demuxers do not implement avformat_seek_file but still support
      // the older keyframe seek API.
      result = av_seek_frame(format, streamIndex, targetTimestamp, AVSEEK_FLAG_BACKWARD);
    }
    if (result >= 0) avcodec_flush_buffers(codec);
  }

  auto convertFrame = [&]() -> VideoFramePtr {
    const int64_t frameTimestamp = source->best_effort_timestamp;
    if (preciseSeek && timeMs > 0 && frameTimestamp != AV_NOPTS_VALUE &&
        frameTimestamp < targetThreshold) {
      av_frame_unref(source);
      return {};
    }

    int width = source->width & ~1;
    int height = source->height & ~1;
    if (!maximumSize.isEmpty()) {
      const bool rotated = quarterTurnsClockwise % 2 != 0;
      const QSize displaySource = rotated ? QSize(height, width) : QSize(width, height);
      QSize displayTarget = displaySource.scaled(maximumSize, Qt::KeepAspectRatio);
      displayTarget.setWidth(std::max(2, displayTarget.width() & ~1));
      displayTarget.setHeight(std::max(2, displayTarget.height() & ~1));
      width = rotated ? displayTarget.height() : displayTarget.width();
      height = rotated ? displayTarget.width() : displayTarget.height();
    }
    if (width <= 0 || height <= 0) return {};
    scaler = sws_getContext(source->width, source->height,
                            static_cast<AVPixelFormat>(source->format),
                            width, height, AV_PIX_FMT_YUV420P,
                            SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!scaler) return {};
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
    return rotateFrame(frame, quarterTurnsClockwise);
  };

  bool reachedEnd = false;
  int lastDecodeError = 0;
  while (!reachedEnd) {
    result = av_read_frame(format, packet);
    if (result < 0) {
      reachedEnd = true;
      if (result != AVERROR_EOF) lastDecodeError = result;
      const int flushResult = avcodec_send_packet(codec, nullptr);
      if (flushResult < 0 && flushResult != AVERROR_EOF)
        lastDecodeError = flushResult;
    } else if (packet->stream_index != streamIndex) {
      av_packet_unref(packet);
      continue;
    } else {
      const int sendResult = avcodec_send_packet(codec, packet);
      av_packet_unref(packet);
      if (sendResult < 0 && sendResult != AVERROR(EAGAIN)) {
        lastDecodeError = sendResult;
        continue;
      }
    }

    while ((result = avcodec_receive_frame(codec, source)) >= 0) {
      const VideoFramePtr displayFrame = convertFrame();
      if (displayFrame) {
        cleanup();
        return displayFrame;
      }
    }
    if (result != AVERROR(EAGAIN) && result != AVERROR_EOF) {
      lastDecodeError = result;
      break;
    }
  }
  if (lastDecodeError < 0) {
    *error = QObject::tr("Decoder %1 failed: %2 (%3)")
                 .arg(QString::fromUtf8(decoder->name),
                      ffmpegError(lastDecodeError))
                 .arg(lastDecodeError);
  } else {
    *error = QObject::tr("Decoder %1 produced no video frame")
                 .arg(QString::fromUtf8(decoder->name));
  }
  cleanup();
  return {};
}

}  // namespace

VideoPreviewLoader::VideoPreviewLoader(QObject* parent) : QThread(parent) { start(QThread::LowPriority); }
VideoPreviewLoader::~VideoPreviewLoader() { shutdown(); }

void VideoPreviewLoader::request(const QString& path, qint64 timeMs,
                                 quint64 requestId, const QSize& maximumSize) {
  QMutexLocker lock(&mutex_);
  request_ = {path, timeMs, requestId, maximumSize};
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
    const VideoFramePtr frame = decodeFrameAt(
        request.path, request.timeMs, request.maximumSize, &error);
    if (frame) emit previewReady(request.id, request.path, frame);
    else emit previewFailed(request.id, request.path, error);
  }
}
