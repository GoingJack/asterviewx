#include "LibraryController.h"

#include "FolderScanner.h"
#include "PlaylistModel.h"
#include "media/MediaTypes.h"

#include <QDir>
#include <QFileInfo>

LibraryController::LibraryController(PlaylistModel& videos, PlaylistModel& images, QObject* parent)
    : QObject(parent), videos_(videos), images_(images) {}

LibraryController::~LibraryController() {
  stopScanning();
}

LibraryController::Input LibraryController::classify(const QStringList& paths, bool acceptAudio) {
  Input input;
  for (const auto& path : paths) {
    const QFileInfo file(path);
    if (file.isDir()) input.directories.append(file.absoluteFilePath());
    else if (acceptAudio && MediaTypes::isAudio(path)) input.audio.append(path);
    else if (MediaTypes::isSubtitle(path)) input.subtitle = path;
    else if (MediaTypes::isImage(path)) input.images.append(path);
    else if (MediaTypes::isVideo(path)) input.videos.append(path);
  }
  input.directories.removeDuplicates();
  return input;
}

int LibraryController::addFiles(const QStringList& files, bool images) {
  if (files.isEmpty()) return -1;
  auto& model = images ? images_ : videos_;
  const int added = model.addFiles(files, false, images);
  // Opening a file already in the library should still select that file.
  const int first = model.indexOf(files.first());
  return first >= 0 ? first : added;
}

void LibraryController::scanFolder(const QString& directory, bool images, bool showFirst) {
  auto* scanner = new FolderScanner(directory, images, this);
  scanners_.insert(scanner);
  connect(scanner, &FolderScanner::pathsFound, this,
          [this, scanner, images, showFirst](const QStringList& paths) {
    // Stop can precede the last batch already queued on the GUI thread.
    if (!scanners_.contains(scanner)) return;
    auto& model = images ? images_ : videos_;
    const int first = model.addFiles(paths, false, images);
    if (first >= 0) emit batchAdded(images, first, showFirst && model.currentIndex() == first);
  });
  connect(scanner, &QThread::finished, this, [this, scanner] { scanners_.remove(scanner); });
  connect(scanner, &QThread::finished, scanner, &QObject::deleteLater);
  scanner->start(QThread::LowPriority);
}

void LibraryController::stopScanning() {
  for (auto* scanner : scanners_) scanner->requestInterruption();
  for (auto* scanner : scanners_) scanner->wait();
  scanners_.clear();
}

void LibraryController::restoreCaptures(const QString& screenshots, const QString& recordings,
                                        const QStringList& extraLocations) {
  const auto collect = [](const QString& dir, const QStringList& filters) {
    QStringList paths;
    if (dir.isEmpty()) return paths;
    const auto files = QDir(dir).entryInfoList(filters, QDir::Files | QDir::Readable,
                                              QDir::Time | QDir::Reversed);
    for (const auto& file : files) paths.append(file.absoluteFilePath());
    return paths;
  };
  images_.prependFiles(collect(screenshots, {"*.png", "*.gif"}), false, true);
  for (const auto& location : extraLocations) {
    // A custom directory can also contain unrelated user files.
    if (location.isEmpty()) continue;
    const auto files = QDir(location).entryInfoList(
        {"AsterViewX Recording *.mp4", "AsterViewX Recording *.gif"},
        QDir::Files | QDir::Readable, QDir::Time);
    QStringList videos, images;
    for (const auto& file : files) {
      if (MediaTypes::isImage(file.fileName())) images << file.absoluteFilePath();
      else videos << file.absoluteFilePath();
    }
    videos_.addFiles(videos);
    images_.prependFiles(images, false, true);
  }
  videos_.addFiles(collect(recordings, {"*.mp4"}));
}
