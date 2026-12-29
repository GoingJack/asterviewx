#include "ThumbnailLoader.h"

#include "PlaylistModel.h"
#include "media/VideoPreviewLoader.h"

#include <QImageReader>
#include <QMutexLocker>

namespace {
// Keep thumbnails sharp even when a 46 px library tile is drawn at 200%.
constexpr QSize kThumbnailSize(96, 96);
}

ThumbnailLoader::ThumbnailLoader(QObject* parent) : QThread(parent) {
  start(QThread::LowPriority);
}

ThumbnailLoader::~ThumbnailLoader() { shutdown(); }

void ThumbnailLoader::request(const QString& path) {
  QMutexLocker lock(&mutex_);
  if (stopping_ || queuedPaths_.contains(path) || activePaths_.contains(path)) return;
  queuedPaths_.insert(path);
  paths_.push_back(path);
  pending_.wakeOne();
}

void ThumbnailLoader::shutdown() {
  {
    QMutexLocker lock(&mutex_);
    if (stopping_) return;
    stopping_ = true;
    pending_.wakeAll();
  }
  wait();
}

void ThumbnailLoader::run() {
  for (;;) {
    QString path;
    {
      QMutexLocker lock(&mutex_);
      while (!stopping_ && paths_.empty()) pending_.wait(&mutex_);
      if (stopping_) return;
      path = std::move(paths_.front());
      paths_.pop_front();
      queuedPaths_.remove(path);
      activePaths_.insert(path);
    }
    QImage image;
    if (PlaylistModel::isSupportedVideo(path)) {
      const auto frame = VideoPreviewLoader::decodeThumbnail(path, QSize(144, 84), &stopping_);
      if (frame) image = frame->toImage();
    } else {
      QImageReader reader(path);
      reader.setAutoTransform(true);
      const QSize sourceSize = reader.size();
      if (sourceSize.isValid())
        reader.setScaledSize(sourceSize.scaled(kThumbnailSize, Qt::KeepAspectRatio));
      image = reader.read();
    }
    if (stopping_) return;
    emit thumbnailReady(path, image);
    {
      QMutexLocker lock(&mutex_);
      activePaths_.remove(path);
    }
  }
}
