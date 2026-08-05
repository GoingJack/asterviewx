#include "VideoMetadataLoader.h"

#include <QFile>

extern "C" {
#include <libavformat/avformat.h>
}

VideoMetadataLoader::VideoMetadataLoader(QObject* parent) : QThread(parent) {
  start(QThread::LowPriority);
}
VideoMetadataLoader::~VideoMetadataLoader() { shutdown(); }

void VideoMetadataLoader::request(const QString& path) {
  QMutexLocker lock(&mutex_);
  if (stopping_ || path.isEmpty() || queuedPaths_.contains(path)) return;
  queuedPaths_.insert(path);
  paths_.push_back(path);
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
    const QByteArray encodedPath = QFile::encodeName(path);
    qint64 durationMs = 0;
    if (avformat_open_input(&format, encodedPath.constData(), nullptr, nullptr) >= 0) {
      if (avformat_find_stream_info(format, nullptr) >= 0 && format->duration != AV_NOPTS_VALUE)
        durationMs = static_cast<qint64>(format->duration / (AV_TIME_BASE / 1000));
    }
    avformat_close_input(&format);
    if (durationMs > 0) emit durationReady(path, durationMs);
  }
}
