#pragma once

#include "VideoFrame.h"

#include <QMutex>
#include <QThread>
#include <QWaitCondition>

// Decodes a single static video frame with FFmpeg. It is deliberately
// independent from libVLC so selecting a video never starts playback.
class VideoPreviewLoader final : public QThread {
  Q_OBJECT

 public:
  explicit VideoPreviewLoader(QObject* parent = nullptr);
  ~VideoPreviewLoader() override;

  void request(const QString& path, qint64 timeMs, quint64 requestId,
               const QSize& maximumSize = {});
  void shutdown();

 signals:
  void previewReady(quint64 requestId, const QString& path, VideoFramePtr frame);
  void previewFailed(quint64 requestId, const QString& path, const QString& error);

 protected:
  void run() override;

 private:
  struct Request {
    QString path;
    qint64 timeMs = 0;
    quint64 id = 0;
    QSize maximumSize;
  };

  QMutex mutex_;
  QWaitCondition pending_;
  Request request_;
  bool hasRequest_ = false;
  bool stopping_ = false;
};
