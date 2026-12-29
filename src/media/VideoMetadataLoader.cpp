#include "VideoMetadataLoader.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
#include <libavutil/rational.h>
}

VideoMetadataLoader::VideoMetadataLoader(QObject* parent) : QThread(parent) {}
VideoMetadataLoader::~VideoMetadataLoader() { shutdown(); }

void VideoMetadataLoader::request(const QString& path) {
  QMutexLocker lock(&mutex_);
  if (stopping_ || path.isEmpty() || queuedPaths_.contains(path)) return;
  queuedPaths_.insert(path);
  paths_.push_back(path);
  if (!isRunning()) start(QThread::LowPriority);
  pending_.wakeOne();
}

void VideoMetadataLoader::shutdown() {
  { QMutexLocker lock(&mutex_); if (stopping_) return; stopping_ = true; pending_.wakeAll(); }
  wait();
}

void VideoMetadataLoader::run() {
  for (;;) {
    QString path;
    { QMutexLocker lock(&mutex_); while (!stopping_ && paths_.empty()) pending_.wait(&mutex_);
      if (stopping_) return; path = std::move(paths_.front()); paths_.pop_front(); queuedPaths_.remove(path); }
    AVFormatContext* format = nullptr;
    // FFmpeg expects UTF-8 paths on Windows; QFile::encodeName() follows the
    // local ANSI code page under Qt 5 and breaks non-ASCII file names.
    const QByteArray encodedPath = path.toUtf8();
    qint64 durationMs = 0;
    int width = 0;
    int height = 0;
    double frameRate = 0.0;
    QString codec;
    QString pixelFormat;
    qint64 bitRate = 0;
    bool hasVideo = false;
    if (avformat_open_input(&format, encodedPath.constData(), nullptr, nullptr) >= 0) {
      if (avformat_find_stream_info(format, nullptr) >= 0) {
        const int streamIndex = av_find_best_stream(
            format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (streamIndex >= 0) {
          const AVStream* stream = format->streams[streamIndex];
          const AVCodecParameters* parameters = stream->codecpar;
          hasVideo = parameters != nullptr;
          if (parameters) {
            width = parameters->width;
            height = parameters->height;
            codec = QString::fromUtf8(avcodec_get_name(parameters->codec_id));
            const char* formatName = av_get_pix_fmt_name(
                static_cast<AVPixelFormat>(parameters->format));
            if (formatName) pixelFormat = QString::fromUtf8(formatName);
            bitRate = parameters->bit_rate;
          }
          const AVRational rate = stream->avg_frame_rate.num > 0
                                      ? stream->avg_frame_rate
                                      : stream->r_frame_rate;
          if (rate.num > 0 && rate.den > 0) frameRate = av_q2d(rate);
          if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0) {
            durationMs = static_cast<qint64>(
                stream->duration * av_q2d(stream->time_base) * 1000.0);
          }
        }
        if (durationMs <= 0 && format->duration != AV_NOPTS_VALUE &&
            format->duration > 0) {
          durationMs = static_cast<qint64>(format->duration) * 1000 / AV_TIME_BASE;
        }
        if (bitRate <= 0) bitRate = format->bit_rate;
      }
    }
    avformat_close_input(&format);
    if (durationMs > 0) emit durationReady(path, durationMs);
    if (hasVideo) {
      emit metadataReady(path, durationMs, width, height, frameRate,
                         codec, pixelFormat, bitRate);
    }
  }
}
