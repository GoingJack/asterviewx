#include "PlaybackController.h"

#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>

PlaybackController::PlaybackController(VideoEngine& engine, std::function<QString()> selectedFile)
    : engine_(engine), selectedFile_(std::move(selectedFile)) {
  connect(&engine_, &VideoEngine::firstFrame, this, &PlaybackController::firstFrame);
  connect(&engine_, &VideoEngine::stateChanged, this, &PlaybackController::stateChanged);
  const auto failed = [this] {
    if (isStarting()) output_ = Output::Preview;
    pauseOnStart_ = false;
  };
  connect(&engine_, &VideoEngine::loadFailed, this, failed);
  connect(&engine_, &VideoEngine::errorOccurred, this, failed);
  connect(&loader_, &VideoPreviewLoader::previewReady, this, &PlaybackController::deliverPreview,
          Qt::QueuedConnection);
  connect(&loader_, &VideoPreviewLoader::previewFailed, this,
          [this](quint64 id, const QString& path, const QString& error) {
    if (id != requestId_ || path != selectedFile_()) return;
    stepping_ = false;
    extraSteps_ = 0;
    emit previewFailed(path, error);
  }, Qt::QueuedConnection);
}

bool PlaybackController::acceptsFrame(quint64 generation) const {
  return generation != 0 && generation == generation_;
}

bool PlaybackController::shouldResume() const {
  return isStarting() ? !pauseOnStart_ : engine_.isPlaying();
}

void PlaybackController::start(qint64 timeMs, VideoEngine::RenderMode mode, WId window,
                               int volume, const QString& subtitle) {
  const auto file = selectedFile_();
  if (file.isEmpty()) return;
  if (previewPath_ != file) {
    invalidatePreview();
    loader_.request(file, timeMs, requestId_);
  }
  output_ = Output::Starting;
  pauseOnStart_ = false;
  started_ = false;
  cancelSeek();
  generation_ = 0;
  if (!engine_.load(file, mode, window)) {
    output_ = Output::Preview;
    return;
  }
  generation_ = engine_.frameGeneration();
  if (!subtitle.isEmpty() && !engine_.addSubtitle(subtitle)) emit subtitleUnavailable();
  engine_.setVolume(volume);
  engine_.playFrom(timeMs);
  QTimer::singleShot(5000, this, [this, generation = generation_] {
    if (isStarting() && acceptsFrame(generation) && generation == engine_.frameGeneration() &&
        engine_.currentFile() == selectedFile_())
      emit firstFrameTimedOut();
  });
}

void PlaybackController::firstFrame(quint64 generation) {
  if (!acceptsFrame(generation)) return;
  started_ = true;
  if (!isStarting() || engine_.currentFile() != selectedFile_()) return;
  output_ = Output::Video;
  emit liveVideoReady();
  if (pauseOnStart_) engine_.pause();
  pauseOnStart_ = false;
}

void PlaybackController::togglePendingPause() {
  // Reopening a slow decoder on every click would block the GUI thread.
  if (!isStarting()) return;
  pauseOnStart_ = !pauseOnStart_;
  emit playButtonChanged(pauseOnStart_, true);
}

void PlaybackController::stateChanged(VideoEngine::State state) {
  if (state == VideoEngine::State::Playing) {
    if (isPausedPreview() || engine_.currentFile() != selectedFile_()) {
      engine_.pause();
      return;
    }
    emit playButtonChanged(isStarting() && pauseOnStart_, true);
  } else {
    emit playButtonChanged(true, state != VideoEngine::State::Error);
  }
}

bool PlaybackController::resumePreview(qint64 timeMs, VideoEngine::RenderMode mode) {
  if (!isPreview() || !started_ || !engine_.isReady() || engine_.currentFile() != selectedFile_() ||
      engine_.renderMode() != mode) return false;
  generation_ = engine_.frameGeneration();
  output_ = Output::Video;
  seek(timeMs);
  engine_.play();
  emit liveVideoReady();
  invalidatePreview();
  return true;
}

bool PlaybackController::pauseForPreview(const QString& file, VideoEngine::RenderMode mode) {
  // Switching back from an image can reuse the last paused live frame.
  const bool retained = started_ && engine_.isReady() && acceptsFrame(engine_.frameGeneration()) &&
                        engine_.currentFile() == file && engine_.renderMode() == mode;
  if (engine_.isReady() && engine_.isPlaying()) {
    positions_[engine_.currentFile()] = std::max<qint64>(0, engine_.time());
    engine_.pause();
  }
  pauseOnStart_ = false;
  if (retained) {
    output_ = Output::Video;
    positions_[file] = std::max<qint64>(0, engine_.time());
  }
  return retained;
}

void PlaybackController::suspendForImage() {
  // Keep a paused live frame for switching back to the video list.
  if (engine_.isReady()) {
    if (!isPreview() && generation_ != 0 && !hasPendingSeek())
      positions_[engine_.currentFile()] = std::max<qint64>(0, engine_.time());
    else
      generation_ = 0;
    engine_.pause();
  }
  output_ = Output::None;
  cancelSeek();
  invalidatePreview();
}

void PlaybackController::stop() {
  if (!isPreview() || engine_.currentFile() == selectedFile_()) {
    engine_.stop();
    started_ = false;
  }
  pauseOnStart_ = false;
  output_ = Output::None;
  generation_ = 0;
  cancelSeek();
}

void PlaybackController::close() {
  output_ = Output::None;
  generation_ = 0;
  started_ = false;
  pauseOnStart_ = false;
  cancelSeek();
  invalidatePreview();
  engine_.close();
}

void PlaybackController::invalidatePreview() {
  ++requestId_;
  previewTimeUs_ = -1;
  previewPath_.clear();
  stepping_ = false;
  extraSteps_ = 0;
  emit previewCleared();
}

void PlaybackController::preview(const QString& file, qint64 timeMs, bool force) {
  if (engine_.isPlaying() && engine_.currentFile() == file) engine_.pause();
  cancelSeek();
  output_ = Output::Preview;
  generation_ = 0;
  if (force) positions_[file] = timeMs;
  if (force || previewPath_ != file || std::abs(previewTimeUs_ - timeMs * 1000) > 1000) {
    invalidatePreview();
    loader_.request(file, timeMs, requestId_);
  }
}

void PlaybackController::step(bool backward, qint64 positionMs) {
  const auto file = selectedFile_();
  if (file.isEmpty() || isStarting()) return;
  if (stepping_) {
    extraSteps_ = std::clamp(extraSteps_ + (backward ? -1 : 1), -20, 20);
    return;
  }
  const bool exact = hasPreview(file) && previewTimeUs_ >= 0;
  const qint64 startUs = exact ? previewTimeUs_ : positionMs * 1000;
  if (engine_.isPlaying()) engine_.pause();
  cancelSeek();
  generation_ = 0;
  output_ = Output::Preview;
  stepping_ = true;
  loader_.requestStep(file, startUs, backward ? -1 : 1, ++requestId_);
}

void PlaybackController::deliverPreview(quint64 id, const QString& path, VideoFramePtr frame) {
  if (!isPreview() || id != requestId_ || path != selectedFile_() || !frame) return;
  previewPath_ = path;
  previewTimeUs_ = frame->presentationUs;
  emit previewReady(frame->toImage());
  if (!stepping_) return;
  stepping_ = false;
  // The preview decoder chooses the frame at or before the requested millisecond.
  const qint64 timeMs = (previewTimeUs_ + 999) / 1000;
  positions_[path] = timeMs;
  emit frameStepped(timeMs);
  if (extraSteps_ != 0) {
    const bool backward = extraSteps_ < 0;
    extraSteps_ += backward ? 1 : -1;
    step(backward, timeMs);
  }
}

void PlaybackController::beginSeek() {
  seeking_ = true;
  resumeAfterSeek_ = engine_.isPlaying() && !isPreview();
}

void PlaybackController::cancelSeek() {
  seeking_ = false;
  resumeAfterSeek_ = false;
  pendingSeekMs_ = -1;
}

void PlaybackController::seek(qint64 timeMs) {
  pendingSeekMs_ = timeMs;
  seekTimer_.start();
  engine_.setTime(timeMs);
}

bool PlaybackController::finishSeek(qint64 timeMs) {
  seeking_ = false;
  const auto file = selectedFile_();
  const bool live = resumeAfterSeek_ && engine_.isReady() && engine_.currentFile() == file;
  resumeAfterSeek_ = false;
  if (live) {
    positions_[file] = timeMs;
    seek(timeMs);
  }
  return live;
}

bool PlaybackController::updatePosition(qint64 timeMs, qint64 durationMs) {
  const auto file = engine_.currentFile();
  if (file.isEmpty() || file != selectedFile_()) return false;
  if (hasPendingSeek()) {
    // Ignore late progress from before a seek. Allow imprecise decoders to
    // recover after the same timeout used by the frame delivery path.
    const auto target = durationMs > 0 ? std::min(pendingSeekMs_, durationMs - 1) : pendingSeekMs_;
    const auto elapsed = seekTimer_.elapsed();
    if (elapsed < 1500 &&
        (timeMs < target || timeMs - target > elapsed * engine_.playbackRate() + 1)) return false;
    pendingSeekMs_ = -1;
  }
  if (output_ != Output::Video || generation_ == 0) return false;
  positions_[file] = timeMs;
  return !seeking_;
}
