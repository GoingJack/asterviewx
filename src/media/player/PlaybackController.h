#pragma once

#include "VideoEngine.h"
#include "media/VideoPreviewLoader.h"

#include <QElapsedTimer>
#include <QHash>

#include <functional>

// Coordinates live VLC output and independently decoded still frames. The
// selection is read at delivery time so a queued frame cannot reopen a file.
class PlaybackController final : public QObject {
  Q_OBJECT

 public:
  PlaybackController(VideoEngine& engine, std::function<QString()> selectedFile);

  bool isStarting() const { return output_ == Output::Starting; }
  bool isPausedPreview() const { return output_ == Output::Preview; }
  bool isPreview() const { return isPausedPreview() || isStarting(); }
  bool hasStarted() const { return started_; }
  bool isStepping() const { return stepping_; }
  bool isSeeking() const { return seeking_; }
  bool hasPendingSeek() const { return pendingSeekMs_ >= 0; }
  bool acceptsFrame(quint64 generation) const;
  bool hasPreview(const QString& file) const { return isPreview() && previewPath_ == file; }
  qint64 previewTimeUs() const { return previewTimeUs_; }
  bool shouldResume() const;

  void start(qint64 timeMs, VideoEngine::RenderMode mode, WId window,
             int volume, const QString& subtitle);
  void togglePendingPause();
  bool resumePreview(qint64 timeMs, VideoEngine::RenderMode mode);
  bool pauseForPreview(const QString& file, VideoEngine::RenderMode mode);
  void suspendForImage();
  void stop();
  void close();

  void preview(const QString& file, qint64 timeMs, bool force = false);
  void invalidatePreview();
  void step(bool backward, qint64 positionMs);
  void beginSeek();
  bool finishSeek(qint64 timeMs);
  void cancelSeek();
  bool updatePosition(qint64 timeMs, qint64 durationMs);

  qint64 position(const QString& path) const { return positions_.value(path); }
  void setPosition(const QString& path, qint64 timeMs) { positions_.insert(path, timeMs); }
  const QHash<QString, qint64>& positions() const { return positions_; }
  void setPositions(const QHash<QString, qint64>& positions) { positions_ = positions; }

 signals:
  void liveVideoReady();
  void previewCleared();
  void previewReady(const QImage& image);
  void previewFailed(const QString& path, const QString& error);
  void frameStepped(qint64 timeMs);
  void playButtonChanged(bool showPlay, bool revealControls);
  void firstFrameTimedOut();
  void subtitleUnavailable();

 private:
  enum class Output { None, Preview, Starting, Video };
  void firstFrame(quint64 generation);
  void stateChanged(VideoEngine::State state);
  void deliverPreview(quint64 requestId, const QString& path, VideoFramePtr frame);
  void seek(qint64 timeMs);

  VideoEngine& engine_;
  const std::function<QString()> selectedFile_;
  VideoPreviewLoader loader_;
  QHash<QString, qint64> positions_;
  Output output_ = Output::None;
  quint64 generation_ = 0;
  bool started_ = false;
  bool pauseOnStart_ = false;

  QString previewPath_;
  quint64 requestId_ = 0;
  qint64 previewTimeUs_ = -1;
  bool stepping_ = false;
  int extraSteps_ = 0;
  bool seeking_ = false;
  bool resumeAfterSeek_ = false;
  qint64 pendingSeekMs_ = -1;
  QElapsedTimer seekTimer_;
};
