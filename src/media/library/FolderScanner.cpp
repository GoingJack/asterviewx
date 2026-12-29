#include "FolderScanner.h"

#include "PlaylistModel.h"

#include <QDir>
#include <QDirIterator>

namespace {
constexpr int kBatchSize = 256;
}

FolderScanner::FolderScanner(QString directory, bool images, QObject* parent)
    : QThread(parent), directory_(std::move(directory)), images_(images) {}

FolderScanner::~FolderScanner() {
  requestInterruption();
  wait();
}

void FolderScanner::run() {
  QStringList batch;
  batch.reserve(kBatchSize);
  QDirIterator iterator(directory_, QDir::Files, QDirIterator::Subdirectories);
  while (!isInterruptionRequested() && iterator.hasNext()) {
    const QString path = iterator.next();
    const bool supported = images_ ? PlaylistModel::isSupportedImage(path)
                                   : PlaylistModel::isSupportedVideo(path);
    if (!supported) continue;
    batch.append(path);
    if (batch.size() == kBatchSize) {
      emit pathsFound(batch);
      batch.clear();
    }
  }
  if (!batch.isEmpty() && !isInterruptionRequested()) emit pathsFound(batch);
}
