#pragma once

#include <QImage>
#include <QMutex>
#include <QSet>
#include <QThread>
#include <QWaitCondition>

#include <deque>

// One lightweight worker for the image list. It decodes only requested paths;
// callers decide which visible rows should be prefetched.
class ThumbnailLoader final : public QThread {
  Q_OBJECT

 public:
  explicit ThumbnailLoader(QObject* parent = nullptr);
  ~ThumbnailLoader() override;
  void request(const QString& path);
  void shutdown();

 signals:
  void thumbnailReady(const QString& path, const QImage& image);

 protected:
  void run() override;

 private:
  QMutex mutex_;
  QWaitCondition pending_;
  std::deque<QString> paths_;
  QSet<QString> queuedPaths_;
  QSet<QString> activePaths_;
  bool stopping_ = false;
};
