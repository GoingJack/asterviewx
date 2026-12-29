#pragma once

#include <QObject>
#include <QSet>
#include <QStringList>

class FolderScanner;
class PlaylistModel;

// Owns import jobs. The models stay on the GUI thread and outlive the jobs.
class LibraryController final : public QObject {
  Q_OBJECT

 public:
  struct Input {
    QStringList videos;
    QStringList images;
    QStringList directories;
    QString subtitle;
    QStringList audio;
  };

  LibraryController(PlaylistModel& videos, PlaylistModel& images, QObject* parent = nullptr);
  ~LibraryController() override;

  static Input classify(const QStringList& paths, bool acceptAudio);
  int addFiles(const QStringList& files, bool images);
  void scanFolder(const QString& directory, bool images, bool showFirst);
  bool isScanning() const { return !scanners_.isEmpty(); }
  void stopScanning();
  void restoreCaptures(const QString& screenshots, const QString& recordings,
                       const QStringList& extraLocations);

 signals:
  void batchAdded(bool images, int first, bool selectFirst);

 private:
  PlaylistModel& videos_;
  PlaylistModel& images_;
  QSet<FolderScanner*> scanners_;
};
