#include "VideoPreviewLoader.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/common.h>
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
  const uint8_t* matrix = nullptr;
#if LIBAVCODEC_VERSION_MAJOR >= 61
  for (int i = 0; i < stream->codecpar->nb_coded_side_data; ++i) {
    const AVPacketSideData& data = stream->codecpar->coded_side_data[i];
    if (data.type == AV_PKT_DATA_DISPLAYMATRIX && data.size >= 9 * sizeof(int32_t))
      matrix = data.data;
  }
#else
  size_t size = 0;
  matrix = av_stream_get_side_data(stream, AV_PKT_DATA_DISPLAYMATRIX, &size);
  if (size < 9 * sizeof(int32_t)) return 0;
#endif
  if (matrix) {
    const double angle = av_display_rotation_get(reinterpret_cast<const int32_t*>(matrix));
    if (std::isfinite(angle)) return (static_cast<int>(std::lround(-angle / 90.0)) % 4 + 4) % 4;
  }
  return 0;
}

void rotatePlane(const uint8_t* input, int sourceStride, int sourceWidth, int sourceHeight,
                 uint8_t* output, int destinationStride, int turnsClockwise) {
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
      output[destinationY * destinationStride + destinationX] = input[y * sourceStride + x];
    }
  }
}

VideoFramePtr rotateFrame(const std::shared_ptr<VideoFrame>& source, int turnsClockwise) {
  if (turnsClockwise == 0) return std::const_pointer_cast<const VideoFrame>(source);
  const bool swapsDimensions = turnsClockwise % 2 != 0;
  const int width = swapsDimensions ? source->size.height() : source->size.width();
  const int height = swapsDimensions ? source->size.width() : source->size.height();
  auto destination = std::make_shared<VideoFrame>();
  if (!destination->allocate(width, height)) return {};
  destination->presentationUs = source->presentationUs;
  for (int plane = 0; plane < 3; ++plane) {
    const int divisor = plane == 0 ? 1 : 2;
    rotatePlane(source->planes[plane].get(), static_cast<int>(source->pitches[plane]),
                source->size.width() / divisor, source->size.height() / divisor,
                destination->planes[plane].get(), static_cast<int>(destination->pitches[plane]),
                turnsClockwise);
  }
  return std::const_pointer_cast<const VideoFrame>(destination);
}

// Use spatial variation within each plane. A solid saturated color can have
// very different Y, U and V values but no detail in any of them.
int thumbnailContrast(const VideoFrame& frame) {
  int contrast = 0;
  for (int plane = 0; plane < 3; ++plane) {
    const int width = frame.size.width() / (plane ? 2 : 1);
    const int height = frame.size.height() / (plane ? 2 : 1);
    // Ignore borders and trim the outer 5% of the histogram so letterboxing,
    // a small logo or a few bright titles cannot rescue a black frame.
    const int dx = width / 8, dy = height / 8;
    int counts[256]{};
    for (int y = dy; y < height - dy; ++y) {
      const auto* row = frame.planes[plane].get() + y * frame.pitches[plane];
      for (int x = dx; x < width - dx; ++x) ++counts[row[x]];
    }
    const int trim = (width - 2 * dx) * (height - 2 * dy) / 20;
    int low = 0, high = 255;
    for (int n = trim; counts[low] <= n; ++low) n -= counts[low];
    for (int n = trim; counts[high] <= n; --high) n -= counts[high];
    contrast = std::max(contrast, high - low);
  }
  return contrast;
}

// Each request owns one demuxer and decoder, including all thumbnail retries.
class PreviewReader {
 public:
  explicit PreviewReader(std::atomic_bool* cancel) : cancelled(cancel) {}
  PreviewReader(const PreviewReader&) = delete;
  PreviewReader& operator=(const PreviewReader&) = delete;
  ~PreviewReader() {
    sws_freeContext(scaler);
    av_frame_free(&source);
    av_frame_free(&prior);
    av_packet_free(&packet);
    avcodec_free_context(&codec);
    avformat_close_input(&format);
  }

  bool open(const QString& path, QString& error, bool forThumbnail);
  VideoFramePtr exact(qint64 timeUs, int direction, const QSize& maximumSize, QString& error);
  VideoFramePtr thumbnail(const QSize& maximumSize);

 private:
  bool stopped() const { return cancelled && cancelled->load(); }
  qint64 timestampUs(const AVFrame* frame) const;
  VideoFramePtr convertFrame(const QSize& maximumSize);
  int nextFrame(int* packetBudget = nullptr);
  bool keyframeNear(int64_t target, AVPacket* best);

  std::atomic_bool* cancelled;
  AVFormatContext* format = nullptr;
  AVCodecContext* codec = nullptr;
  AVStream* stream = nullptr;
  AVPacket* packet = nullptr;
  AVFrame* source = nullptr;
  AVFrame* prior = nullptr;
  SwsContext* scaler = nullptr;
  int streamIndex = -1;
  int quarterTurnsClockwise = 0;
  int64_t start = 0;
  static constexpr AVRational microseconds{1, 1000000};
};

bool PreviewReader::open(const QString& path, QString& error, bool forThumbnail) {
  if (stopped()) return false;
  format = avformat_alloc_context();
  if (!format) {
    error = QObject::tr("Unable to allocate the preview reader.");
    return false;
  }
  if (cancelled) {
    format->interrupt_callback.callback = [](void* flag) -> int {
      return static_cast<std::atomic_bool*>(flag)->load() ? 1 : 0;
    };
    format->interrupt_callback.opaque = cancelled;
  }

  // FFmpeg's Windows file APIs expect UTF-8 and perform their own conversion
  // to wide paths. QFile::encodeName() uses the active ANSI code page in Qt 5
  // and therefore cannot open Chinese or other non-ASCII file names.
  const QByteArray encodedPath = path.toUtf8();
  int result = avformat_open_input(&format, encodedPath.constData(), nullptr, nullptr);
  if (result < 0) {
    error = ffmpegError(result);
    return false;
  }
  result = avformat_find_stream_info(format, nullptr);
  if (result < 0) {
    error = ffmpegError(result);
    return false;
  }
  streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (streamIndex < 0) {
    error = QObject::tr("No video stream found");
    return false;
  }

  stream = format->streams[streamIndex];
  quarterTurnsClockwise = displayQuarterTurnsClockwise(stream);
  const AVCodecParameters* parameters = stream->codecpar;
  // FFmpeg's native AV1 decoder can select VideoToolbox even when the current
  // Mac cannot decode the stream in hardware, then fail with ENOSYS instead of
  // falling back to software. Prefer dav1d whenever the SDK provides it.
  const AVCodec* decoder =
      parameters->codec_id == AV_CODEC_ID_AV1 ? avcodec_find_decoder_by_name("libdav1d") : nullptr;
  if (!decoder) decoder = avcodec_find_decoder(parameters->codec_id);
  if (!decoder) {
    error = QObject::tr("No decoder available for codec %1")
                .arg(QString::fromUtf8(avcodec_get_name(parameters->codec_id)));
    return false;
  }
  codec = avcodec_alloc_context3(decoder);
  if (!codec) {
    error = QObject::tr("Unable to allocate decoder %1").arg(QString::fromUtf8(decoder->name));
    return false;
  }
  result = avcodec_parameters_to_context(codec, parameters);
  if (result < 0) {
    error = QObject::tr("Unable to configure decoder %1: %2 (%3)")
                .arg(QString::fromUtf8(decoder->name), ffmpegError(result))
                .arg(result);
    return false;
  }
  if (forThumbnail) codec->thread_count = 1;
  result = avcodec_open2(codec, decoder, nullptr);
  if (result < 0) {
    error = QObject::tr("Unable to open decoder %1: %2 (%3)")
                .arg(QString::fromUtf8(decoder->name), ffmpegError(result))
                .arg(result);
    return false;
  }
  packet = av_packet_alloc();
  source = av_frame_alloc();
  prior = av_frame_alloc();
  if (!packet || !source || !prior) {
    error = QObject::tr("Unable to allocate video frame");
    return false;
  }

  start = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
  return true;
}

qint64 PreviewReader::timestampUs(const AVFrame* frame) const {
  if (frame->best_effort_timestamp == AV_NOPTS_VALUE) return -1;
  return av_rescale_q(av_sat_sub64(frame->best_effort_timestamp, start), stream->time_base,
                      microseconds);
}

VideoFramePtr PreviewReader::convertFrame(const QSize& maximumSize) {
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
  scaler = sws_getCachedContext(scaler, source->width, source->height,
                                static_cast<AVPixelFormat>(source->format), width, height,
                                AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (!scaler) return {};
  auto frame = std::make_shared<VideoFrame>();
  if (!frame->allocate(width, height)) return {};
  frame->presentationUs = std::max<qint64>(0, timestampUs(source));
  uint8_t* output[4]{};
  int outputLines[4]{};
  for (int i = 0; i < 3; ++i) {
    output[i] = frame->planes[i].get();
    outputLines[i] = int(frame->pitches[i]);
  }
  if (sws_scale(scaler, source->data, source->linesize, 0, source->height, output, outputLines) !=
      height)
    return {};
  return rotateFrame(frame, quarterTurnsClockwise);
}

int PreviewReader::nextFrame(int* packetBudget) {
  int lastError = 0;
  while (!stopped()) {
    int result = avcodec_receive_frame(codec, source);
    if (result == AVERROR_EOF && lastError) return lastError;
    if (result != AVERROR(EAGAIN)) return result;
    if (packetBudget && --*packetBudget < 0) return AVERROR_EXIT;
    result = av_read_frame(format, packet);
    if (result == AVERROR_EOF) {
      result = avcodec_send_packet(codec, nullptr);
    } else if (result >= 0) {
      result = packet->stream_index == streamIndex ? avcodec_send_packet(codec, packet) : 0;
      av_packet_unref(packet);
      // After a seek a bad packet need not invalidate the next decodable frame.
      if (result == AVERROR_INVALIDDATA) {
        lastError = result;
        continue;
      }
    }
    if (result < 0) return result;
  }
  return AVERROR_EXIT;
}

VideoFramePtr PreviewReader::exact(qint64 timeUs, int direction, const QSize& maximumSize,
                                   QString& error) {
  timeUs = std::max<qint64>(0, timeUs);
  const int64_t targetTimestamp = av_rescale_q(timeUs, microseconds, stream->time_base) + start;
  // If the selected frame is a keyframe, seeking to it would hide its
  // predecessor. Seek one stream tick earlier and decode in presentation order.
  const int64_t seekTimestamp = std::max(start, targetTimestamp - (direction < 0 ? 1 : 0));
  if (seekTimestamp > start) {
    int result = avformat_seek_file(format, streamIndex, INT64_MIN, seekTimestamp, seekTimestamp,
                                    AVSEEK_FLAG_BACKWARD);
    if (result < 0)
      result = av_seek_frame(format, streamIndex, seekTimestamp, AVSEEK_FLAG_BACKWARD);
    if (result >= 0) avcodec_flush_buffers(codec);
  }

  int result;
  while ((result = nextFrame()) >= 0) {
    const qint64 pts = timestampUs(source);
    // A scaled hover preview must show the frame at the cursor, too.
    // Only scale once we have found the actual presentation timestamp.
    if (pts >= 0) {
      const bool before = direction < 0 ? pts < timeUs : pts <= timeUs;
      if (before && !(direction == 0 && pts == timeUs)) {
        av_frame_unref(prior);
        av_frame_move_ref(prior, source);
        continue;
      }
      if (direction <= 0 && prior->data[0] && !(direction == 0 && pts == timeUs))
        std::swap(source, prior);
    }
    auto frame = convertFrame(maximumSize);
    if (!frame) error = QObject::tr("Unable to convert the video frame.");
    return frame;
  }
  if (stopped()) return {};
  if (result == AVERROR_EOF && prior->data[0]) {
    // Seeking to the end, or advancing beyond the last frame, keeps it visible.
    std::swap(source, prior);
    return convertFrame(maximumSize);
  }
  if (result != AVERROR_EOF) {
    error = QObject::tr("Decoder %1 failed: %2 (%3)")
                .arg(QString::fromUtf8(codec->codec->name), ffmpegError(result))
                .arg(result);
  } else {
    error = QObject::tr("Decoder %1 produced no video frame")
                .arg(QString::fromUtf8(codec->codec->name));
  }
  return {};
}

// Compare the actual presentation times of neighboring key packets. The
// container index can hold decode times instead, particularly with B-frames.
bool PreviewReader::keyframeNear(int64_t target, AVPacket* best) {
  if (av_seek_frame(format, streamIndex, target, AVSEEK_FLAG_BACKWARD) < 0) return false;
  av_packet_unref(best);
  int64_t distance = INT64_MAX;
  // Limit read-ahead for sparse or missing keyframes. No intervening video
  // frames need to be decoded, even for high-frame-rate 4K clips.
  int64_t bytes = 0;
  for (int i = 0; i < 1024 && bytes < 16 * 1024 * 1024 && !stopped(); ++i) {
    if (av_read_frame(format, packet) < 0) break;
    bytes += packet->size;
    const bool video = packet->stream_index == streamIndex;
    const int64_t dts = packet->dts;
    const int64_t pts = packet->pts != AV_NOPTS_VALUE ? packet->pts : dts;
    const bool key = video && (packet->flags & AV_PKT_FLAG_KEY);
    if (key) {
      const int64_t delta = av_sat_sub64(std::max(pts, target), std::min(pts, target));
      if (!best->size || delta < distance) {
        av_packet_unref(best);
        av_packet_move_ref(best, packet);
        distance = delta;
      }
    }
    av_packet_unref(packet);
    if (key && (pts == AV_NOPTS_VALUE || pts >= target)) break;
    if (video && best->size && av_sat_sub64(dts, target) >= distance) break;
  }
  return best->size > 0;
}

VideoFramePtr PreviewReader::thumbnail(const QSize& maximumSize) {
  constexpr int kMinimumContrast = 16;
  VideoFramePtr fallback;
  int bestContrast = -1;
  const auto consider = [&] {
    const auto frame = convertFrame(maximumSize);
    if (!frame) return false;
    const int contrast = thumbnailContrast(*frame);
    if (contrast > bestContrast) {
      fallback = frame;
      bestContrast = contrast;
    }
    return contrast >= kMinimumContrast;
  };

  int64_t duration = stream->duration;
  if (duration <= 0 && format->duration > 0)
    duration = av_rescale_q(format->duration, microseconds, stream->time_base);
  const bool seekable = !format->pb || (format->pb->seekable & AVIO_SEEKABLE_NORMAL);
  if (duration > 0 && seekable) {
    AVPacket* key = av_packet_alloc();
    int64_t last = AV_NOPTS_VALUE;
    for (int percent : {10, 30, 50, 75}) {
      if (!key || stopped()) break;
      const int64_t target = av_sat_add64(start, av_rescale(duration, percent, 100));
      if (!keyframeNear(target, key) || stopped()) continue;
      const int64_t pts = key->pts != AV_NOPTS_VALUE ? key->pts : key->dts;
      if (pts != AV_NOPTS_VALUE && pts == last) continue;
      last = pts;
      avcodec_flush_buffers(codec);
      if (avcodec_send_packet(codec, key) < 0) continue;
      // Drain delayed decoders without feeding a whole GOP.
      int result = avcodec_receive_frame(codec, source);
      if (result == AVERROR(EAGAIN) && avcodec_send_packet(codec, nullptr) == 0)
        result = avcodec_receive_frame(codec, source);
      if (result == 0 && consider()) break;
    }
    av_packet_free(&key);
    if (stopped()) return {};
    if (bestContrast >= kMinimumContrast) return fallback;

    // Short recordings may only have one keyframe, often a blank opening.
    // Try ordinary frames too, starting from the keyframe before the middle.
    const int64_t middle = av_sat_add64(start, duration / 2);
    if (av_seek_frame(format, streamIndex, middle, AVSEEK_FLAG_BACKWARD) < 0)
      av_seek_frame(format, streamIndex, start, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(codec);
  }
  // Bound work even when the video ends before other tracks. Sample the
  // first few frames densely so a clip shorter than a sample interval works.
  int packetBudget = 1024;
  for (int i = 0; i < 64 && nextFrame(&packetBudget) >= 0; ++i) {
    if ((i < 8 || i % 8 == 0 || i == 63) && consider()) break;
  }
  return stopped() ? VideoFramePtr{} : fallback;
}

}  // namespace

VideoFramePtr VideoPreviewLoader::decode(const QString& path, qint64 timeUs, int direction,
                                         const QSize& maximumSize, QString* error,
                                         std::atomic_bool* cancelled) {
  QString localError;
  if (!error) error = &localError;
  error->clear();
  PreviewReader reader(cancelled);
  if (!reader.open(path, *error, false)) return {};
  return reader.exact(timeUs, direction, maximumSize, *error);
}

VideoFramePtr VideoPreviewLoader::decodeThumbnail(const QString& path, const QSize& maximumSize,
                                                  std::atomic_bool* cancelled) {
  QString error;
  PreviewReader reader(cancelled);
  if (!reader.open(path, error, true)) return {};
  return reader.thumbnail(maximumSize);
}

VideoPreviewLoader::VideoPreviewLoader(QObject* parent) : QThread(parent) {}
VideoPreviewLoader::~VideoPreviewLoader() {
  shutdown();
}

void VideoPreviewLoader::request(const QString& path, qint64 timeMs, quint64 requestId,
                                 const QSize& maximumSize) {
  QMutexLocker lock(&mutex_);
  if (stopping_) return;
  if (!isRunning()) start(QThread::LowPriority);
  request_ = {path, timeMs * 1000, 0, requestId, maximumSize};
  cancelled_ = true;
  hasRequest_ = true;
  pending_.wakeOne();
}

void VideoPreviewLoader::requestStep(const QString& path, qint64 fromUs, int direction,
                                     quint64 requestId) {
  QMutexLocker lock(&mutex_);
  if (stopping_) return;
  if (!isRunning()) start(QThread::LowPriority);
  request_ = {path, fromUs, direction, requestId, {}};
  cancelled_ = true;
  hasRequest_ = true;
  pending_.wakeOne();
}

void VideoPreviewLoader::shutdown() {
  {
    QMutexLocker lock(&mutex_);
    if (stopping_) return;
    stopping_ = true;
    cancelled_ = true;
    pending_.wakeAll();
  }
  wait();
}

void VideoPreviewLoader::run() {
  for (;;) {
    Request request;
    {
      QMutexLocker lock(&mutex_);
      while (!stopping_ && !hasRequest_) pending_.wait(&mutex_);
      if (stopping_) return;
      request = request_;
      hasRequest_ = false;
      cancelled_ = false;
    }
    QString error;
    const VideoFramePtr frame = decode(request.path, request.timeUs, request.direction,
                                       request.maximumSize, &error, &cancelled_);
    if (cancelled_) continue;
    if (frame)
      emit previewReady(request.id, request.path, frame);
    else
      emit previewFailed(request.id, request.path, error);
  }
}
