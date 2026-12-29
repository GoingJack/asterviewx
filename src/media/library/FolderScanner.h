#pragma once

#include <QThread>

// Enumerates supported media paths off the GUI thread. It deliberately sends
// paths only: decoding images and generating thumbnails remain lazy.
class FolderScanner final : public QThread {
  Q_OBJECT

 public:
  FolderScanner(QString directory, bool images, QObject* parent = nullptr);
  ~FolderScanner() override;

 signals:
  void pathsFound(const QStringList& paths);

 protected:
  void run() override;

 private:
  QString directory_;
  bool images_ = false;
};
