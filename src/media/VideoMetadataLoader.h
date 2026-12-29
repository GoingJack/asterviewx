#pragma once

#include <QMutex>
#include <QSet>
#include <QThread>
#include <QWaitCondition>

#include <deque>

// Reads container duration only; it never decodes video frames.
class VideoMetadataLoader final : public QThread {
  Q_OBJECT

 public:
  explicit VideoMetadataLoader(QObject* parent = nullptr);
  ~VideoMetadataLoader() override;
  void request(const QString& path);
  void shutdown();

signals:
  void durationReady(const QString& path, qint64 durationMs);
  void metadataReady(const QString& path, qint64 durationMs,
                     int width, int height, double frameRate,
                     const QString& codec, const QString& pixelFormat,
                     qint64 bitRate);

 protected:
  void run() override;

 private:
  QMutex mutex_;
  QWaitCondition pending_;
  std::deque<QString> paths_;
  QSet<QString> queuedPaths_;
  bool stopping_ = false;
};
