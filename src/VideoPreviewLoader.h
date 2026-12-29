#pragma once

#include "VideoFrame.h"

#include <QMutex>
#include <QThread>
#include <QWaitCondition>

#include <atomic>

// Decodes a single static video frame with FFmpeg. It is deliberately
// independent from libVLC so selecting a video never starts playback.
class VideoPreviewLoader final : public QThread {
  Q_OBJECT

 public:
  explicit VideoPreviewLoader(QObject* parent = nullptr);
  ~VideoPreviewLoader() override;

  void request(const QString& path, qint64 timeMs, quint64 requestId,
               const QSize& maximumSize = {});
  void requestStep(const QString& path, qint64 fromUs, int direction, quint64 requestId);
  // direction is -1 (strict predecessor), 0 (frame at time), or +1
  // (strict successor). Keep microseconds across steps, including VFR clips.
  static VideoFramePtr decode(const QString& path, qint64 timeUs, int direction,
                              const QSize& maximumSize, QString* error,
                              std::atomic_bool* cancelled = nullptr);
  // Only library covers may substitute a nearby, more representative frame.
  static VideoFramePtr decodeThumbnail(const QString& path, const QSize& maximumSize,
                                       std::atomic_bool* cancelled = nullptr);
  void shutdown();

 signals:
  void previewReady(quint64 requestId, const QString& path, VideoFramePtr frame);
  void previewFailed(quint64 requestId, const QString& path, const QString& error);

 protected:
  void run() override;

 private:
  struct Request {
    QString path;
    qint64 timeUs = 0;
    int direction = 0;
    quint64 id = 0;
    QSize maximumSize;
  };

  QMutex mutex_;
  QWaitCondition pending_;
  Request request_;
  std::atomic_bool cancelled_{false};
  bool hasRequest_ = false;
  bool stopping_ = false;
};
