#include "MainWindow.h"

#include "app/settings/AppSettings.h"
#include "base/Format.h"
#include "media/VideoMetadataLoader.h"
#include "media/VideoPreviewLoader.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/player/VideoStill.h"
#include "media/player/YuvOpenGLWidget.h"
#include "ui/AppIcons.h"
#include "ui/controls/AppControls.h"
#include "ui/menu/AppMenu.h"

#include <QAction>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>

#include <algorithm>
#include <climits>
#include <utility>

void MainWindow::connectPlaybackSignals() {
  connect(playButton_, &QPushButton::clicked, this, &MainWindow::togglePlayback);
  connect(playbackRateMenu_, &QMenu::triggered, this, [this](QAction* action) {
    const bool applied = engine_.setPlaybackRate(action->data().toFloat());
    updatePlaybackRateControls();
    if (!applied) return showRecordNotice(tr("Speed unavailable"));
    showRecordNotice(playbackRateMenu_->title());
    scheduleSaveSettings();
  });
  connect(muteButton_, &QPushButton::clicked, this, [this] {
    engine_.toggleMute();
    volumeSlider_->setValue(engine_.volume());
  });
  connect(volumeSlider_, &QSlider::valueChanged, this, &MainWindow::updateVolume);
  connect(positionSlider_, &QSlider::sliderPressed, this, &MainWindow::beginSeek);
  connect(positionSlider_, &QSlider::sliderReleased, this, &MainWindow::finishSeek);
  connect(positionSlider_, &AppSlider::pointerMoved, this, [this](int x) {
    if (positionSlider_->isSliderDown())
      updateTimeLabel(positionSlider_->value(), positionSlider_->maximum());
    updateTimelinePreview(x);
  });
  connect(positionSlider_, &AppSlider::pointerReleased, this, [this](int x, bool inside) {
    if (!inside) hideTimelinePreview();
    else if (x != pendingTimelinePreviewSliderX_) updateTimelinePreview(x);
  });
  connect(volumeSlider_, &AppSlider::pointerReleased, this, [this](int, bool inside) {
    if (!inside) volumeHideTimer_->start(220);
  });

  connect(&engine_, &VideoEngine::frameReady, this, [this](quint64 generation, VideoFramePtr frame) {
    if (playback_.acceptsFrame(generation)) yuvWidget_->present(std::move(frame));
  });
  connect(&playback_, &PlaybackController::liveVideoReady, this, &MainWindow::showLiveVideo);
  connect(&playback_, &PlaybackController::playButtonChanged, this,
          [this](bool showPlay, bool reveal) {
    updatePlayButton(showPlay);
    if (reveal) showControlsTemporarily();
  });
  connect(&playback_, &PlaybackController::subtitleUnavailable, this, [this] {
    showRecordNotice(tr("Could not load the selected subtitle."));
  });
  connect(&playback_, &PlaybackController::firstFrameTimedOut, this, [this] {
    if (engine_.renderMode() == VideoEngine::RenderMode::OpenGL) {
      openGlAvailable_ = false;
      switchRenderer();
      showRecordNotice(tr("No OpenGL frames received. Using VLC native video."));
    } else {
      const auto position = positionSlider_->value();
      playback_.close();
      showPausedVideoFrameAt(position);
      showRecordNotice(tr("No video output. Playback stopped."));
    }
  });
  connect(yuvWidget_, &YuvOpenGLWidget::initializationFailed, this, [this] {
    if (!openGlAvailable_) return;
    openGlAvailable_ = false;
    switchRenderer();
    showRecordNotice(tr("OpenGL unavailable. Using VLC native video."));
  }, Qt::QueuedConnection);
  connect(videoStack_, &QStackedWidget::currentChanged, this, &MainWindow::updateFpsVisibility);
  connect(yuvWidget_, &YuvOpenGLWidget::renderFpsChanged, this,
          [this](double fps) {
            renderedFps_ = fps;
            fpsLabel_->setText(QStringLiteral("FPS %1").arg(fps, 0, 'f', 1));
            fpsLabel_->adjustSize();
            updateFpsVisibility();
            if (fpsLabel_->isVisible()) fpsLabel_->raise();
          });
  connect(&playback_, &PlaybackController::previewCleared, videoPreviewWidget_, &VideoStill::clearFrame);
  connect(&playback_, &PlaybackController::previewReady, this, [this](const QImage& image) {
    videoPreviewWidget_->present(image);
    videoStack_->setCurrentWidget(videoPreviewWidget_);
  });
  connect(&playback_, &PlaybackController::frameStepped, this, [this](qint64 timeMs) {
    setVideoTimeline(timeMs, playlistModel_->durationAt(playlistModel_->currentIndex()));
  });
  connect(&playback_, &PlaybackController::previewFailed, this,
          [this](const QString& path, const QString& error) {
    showRecordNotice(tr("Unable to load preview: %1 (%2)").arg(QFileInfo(path).fileName(), error));
  });
  connect(timelinePreviewLoader_, &VideoPreviewLoader::previewReady, this,
          [this](quint64 requestId, const QString& path, VideoFramePtr frame) {
            if (!timelinePreview_->isVisible() ||
                requestId != timelinePreviewRequestId_ ||
                path != timelinePreviewPath_)
              return;
            const QImage image = frame->toImage();
            if (!image.isNull()) {
              // The decoder already constrains the frame to the preview's
              // maximum bounds. Size the popup to that exact aspect ratio
              // instead of cropping portrait video into a landscape box.
              timelinePreviewImage_->setPixmap(QPixmap::fromImage(image));
              timelinePreviewImage_->resize(image.size());
              positionTimelinePreview();
            }
          }, Qt::QueuedConnection);
  connect(videoMetadataLoader_, &VideoMetadataLoader::durationReady, this,
          [this](const QString& path, qint64 durationMs) {
            const int row = playlistModel_->indexOf(path);
            if (row >= 0) {
              playlistModel_->setDuration(row, durationMs);
              if (row == playlistModel_->currentIndex() && !showingImageList_ && !playback_.isSeeking() &&
                  !playback_.hasPendingSeek()) {
                const qint64 timeMs = !playback_.isPreview() && engine_.currentFile() == path
                                          ? std::max<qint64>(0, engine_.time())
                                          : playback_.position(path);
                setVideoTimeline(timeMs, durationMs);
              }
            }
          }, Qt::QueuedConnection);
  connect(videoMetadataLoader_, &VideoMetadataLoader::metadataReady, this,
          [this](const QString& path, qint64 durationMs, int width, int height,
                 double frameRate, const QString& codec,
                 const QString& pixelFormat, qint64 bitRate) {
            videoInfoCache_.insert(path, {durationMs, width, height, frameRate,
                                          codec, pixelFormat, bitRate});
            if (showVideoInfo_) updateVideoInfoVisibility();
          }, Qt::QueuedConnection);
  connect(&engine_, &VideoEngine::positionChanged, this, &MainWindow::updatePosition);
  connect(&engine_, &VideoEngine::loaded, this, [this](const QString& file) {
    Q_UNUSED(file);
    syncControlAvailability();
    showControlsTemporarily();
  });
  connect(&engine_, &VideoEngine::loadFailed, this, [this](const QString& message) {
    syncControlAvailability();
    QMessageBox::critical(this, tr("Load failed"), message);
  });
  connect(&engine_, &VideoEngine::errorOccurred, this, [this](const QString& message) {
    QMessageBox::warning(this, tr("Playback error"), message);
  });
  connect(&engine_, &VideoEngine::playbackEnded, this, &MainWindow::handlePlaybackEnded);
}

QString MainWindow::checkedVideoFile(int index) {
  if (index < 0 || index >= playlistModel_->rowCount()) return {};
  const QString file = playlistModel_->fileAt(index);
  if (!QFileInfo::exists(file)) {
    removePlaylistItems({playlistModel_->index(index)});
    showRecordNotice(tr("Removed missing video: %1").arg(QFileInfo(file).fileName()));
    return {};
  }
  if (playlistModel_->currentIndex() != index) {
    hideTimelinePreview();
    playback_.cancelSeek();
  }
  return file;
}

void MainWindow::showLiveVideo() {
  videoStack_->setCurrentWidget(engine_.renderMode() == VideoEngine::RenderMode::OpenGL
                                    ? static_cast<QWidget*>(yuvWidget_)
                                    : nativeWidget_);
  layoutControls();
}

void MainWindow::previewVideoIndex(int index) {
  playPlaylistIndex(index, false);
}

void MainWindow::playPlaylistIndex(int index, bool play) {
  const QString file = checkedVideoFile(index);
  if (file.isEmpty()) return;
  showingImage_ = false;
  controlsHideTimer_->start();
  fadeControls(true);
  activateList(false);
  playlistModel_->setCurrentIndex(index);
  if (play) {
    loadCurrent(playback_.position(file));
    return;
  }

  const bool useLiveFrame = playback_.pauseForPreview(file, selectedRenderMode());
  const qint64 time = playback_.position(file);
  const auto duration = playlistModel_->durationAt(index);
  if (useLiveFrame) {
    setVideoTimeline(time, std::max(duration, engine_.duration()));
    showLiveVideo();
  } else {
    setVideoTimeline(time, duration);
    videoStack_->setCurrentWidget(videoPreviewWidget_);
    playback_.preview(file, time);
  }
  setVideoTitle(file);
}

void MainWindow::setVideoTimeline(qint64 timeMs, qint64 durationMs) {
  durationMs = std::max<qint64>(0, durationMs);
  timeMs = std::max<qint64>(0, timeMs);
  if (durationMs > 0) timeMs = std::min(timeMs, durationMs);
  positionSlider_->setRange(0, static_cast<int>(std::min<qint64>(durationMs, INT_MAX)));
  positionSlider_->setValue(static_cast<int>(std::min<qint64>(timeMs, INT_MAX)));
  updateTimeLabel(timeMs, durationMs);
}

void MainWindow::updateTimeLabel(qint64 timeMs, qint64 durationMs) {
  timeLabel_->setText(Format::time(timeMs, durationMs) + " / " + Format::time(durationMs));
}

void MainWindow::showPausedVideoFrameAt(qint64 timeMs) {
  const int currentIndex = playlistModel_->currentIndex();
  if (currentIndex < 0 || showingImageList_) return;

  const QString file = playlistModel_->fileAt(currentIndex);
  const qint64 duration = std::max(
      playlistModel_->durationAt(currentIndex),
      engine_.currentFile() == file ? engine_.duration() : qint64{0});
  timeMs = std::max<qint64>(0, timeMs);
  if (duration > 0) timeMs = std::min(timeMs, duration);
  setVideoTimeline(timeMs, duration);
  videoStack_->setCurrentWidget(videoPreviewWidget_);
  playback_.preview(file, timeMs, true);
}

void MainWindow::stepVideoFrame(bool backward) {
  if (selectedVideoFile().isEmpty() || playback_.isStarting()) return;
  playback_.step(backward, positionSlider_->value());
  showControlsTemporarily();
}

void MainWindow::seekBy(qint64 milliseconds) {
  const int duration = positionSlider_->maximum();
  if (selectedVideoFile().isEmpty() || playback_.isStarting() || playback_.isSeeking() || duration <= 0) return;
  const int current = positionSlider_->value();
  const auto target = std::clamp<qint64>(current + milliseconds, 0, duration - 1);
  // Holding an arrow at either end should not keep restarting the decoder.
  if (target != current) {
    beginSeek();
    positionSlider_->setValue(static_cast<int>(target));
    finishSeek();
  }
  showControlsTemporarily();
}

void MainWindow::updateTimelinePreview(int sliderX) {
  const int currentIndex = playlistModel_->currentIndex();
  if (showingImageList_ || currentIndex < 0 || !positionSlider_->isEnabled() ||
      positionSlider_->maximum() <= positionSlider_->minimum()) {
    hideTimelinePreview();
    return;
  }

  const QString currentFile = playlistModel_->fileAt(currentIndex);
  if (!timelinePreviewPath_.isEmpty() && timelinePreviewPath_ != currentFile) {
    timelinePreviewImage_->clear();
    timelinePreviewPath_ = currentFile;
    ++timelinePreviewRequestId_;
  }

  sliderX = std::clamp(sliderX, 0, positionSlider_->width());
  pendingTimelinePreviewSliderX_ = sliderX;
  pendingTimelinePreviewTimeMs_ = positionSlider_->isSliderDown()
      ? positionSlider_->value() : positionSlider_->valueAt(sliderX);
  timelinePreviewTime_->setText(
      Format::time(pendingTimelinePreviewTimeMs_, positionSlider_->maximum()));

  positionTimelinePreview();
  timelinePreview_->show();
  timelinePreview_->raise();

  // Debounce decoding until the pointer briefly settles. Restarting the timer
  // is important: invalidating every in-flight request while the mouse moves
  // faster than FFmpeg can decode would leave the preview permanently blank.
  timelinePreviewTimer_->start();
}

void MainWindow::positionTimelinePreview() {
  // A portrait frame may be narrower than the hours, minutes and seconds.
  // Keep its aspect ratio and give the time badge the space it needs.
  timelinePreviewTime_->adjustSize();
  const int width = std::max(timelinePreviewImage_->width() + 2, timelinePreviewTime_->width() + 12);
  const int height = std::max(timelinePreviewImage_->height() + 2, timelinePreviewTime_->height() + 12);
  timelinePreview_->setFixedSize(width, height);
  timelinePreviewImage_->move((width - timelinePreviewImage_->width()) / 2, 1);
  timelinePreviewTime_->move((width - timelinePreviewTime_->width()) / 2,
                             height - timelinePreviewTime_->height() - 6);
  const QPoint sliderPosition = positionSlider_->mapTo(
      videoStack_, QPoint(pendingTimelinePreviewSliderX_, 0));
  const int maximumLeft = std::max(8, videoStack_->width() - timelinePreview_->width() - 8);
  const int left = std::clamp(sliderPosition.x() - timelinePreview_->width() / 2,
                              8, maximumLeft);
  // Anchor to the complete control bar rather than the slider itself. The
  // slider sits near the bar's vertical center, which previously made the
  // preview overlap and get partially covered by the controls.
  const int top = std::max(8, controls_->geometry().top() -
                                  timelinePreview_->height() - 10);
  timelinePreview_->move(left, top);
}

void MainWindow::hideTimelinePreview() {
  if (!timelinePreview_) return;
  timelinePreview_->hide();
  timelinePreviewImage_->clear();
  timelinePreviewImage_->resize(198, 112);
  timelinePreviewPath_.clear();
  if (timelinePreviewTimer_) timelinePreviewTimer_->stop();
  ++timelinePreviewRequestId_;
}

void MainWindow::requestVideoDurations(const QModelIndex&, int first, int last) {
  if (!videoMetadataLoader_) return;
  for (int row = first; row <= last; ++row) {
    if (playlistModel_->durationAt(row) <= 0)
      videoMetadataLoader_->request(playlistModel_->fileAt(row));
  }
}

void MainWindow::playCurrent() {
  const int index = playlistModel_->currentIndex();
  if (index < 0 || playback_.resumePreview(positionSlider_->value(), selectedRenderMode())) return;
  if (playback_.isPreview() || engine_.currentFile() != playlistModel_->fileAt(index))
    playPlaylistIndex(index);
  else
    engine_.play();
}

void MainWindow::previousMedia() {
  const int index = adjacentIndex(false, false);
  if (index >= 0) playPlaylistIndex(index);
}

void MainWindow::nextMedia() {
  const int index = adjacentIndex(true, false);
  if (index >= 0) playPlaylistIndex(index);
}

int MainWindow::adjacentIndex(bool forward, bool automatic) const {
  if (showingImageList_ || !playlistPanel_) return -1;
  const int current = playlistPanel_->browsePosition(playlistModel_->currentIndex());
  const int position = PlaylistNavigation::adjacent(current, playlistPanel_->browseCount(),
                                                     playMode_, forward, automatic);
  return playlistPanel_->sourceRowAt(position);
}

void MainWindow::handlePlaybackEnded() {
  if (showingImageList_ || playback_.isPausedPreview() ||
      engine_.currentFile() != selectedVideoFile()) return;
  const QString endedFile = engine_.currentFile();
  if (!endedFile.isEmpty()) playback_.setPosition(endedFile, 0);
  const int next = adjacentIndex(true, true);
  if (next >= 0) {
    playPlaylistIndex(next);
  } else {
    stopPlayback();
  }
}

void MainWindow::updatePlayButton(bool showPlay) {
  playButton_->setIcon(AppIcons::get(showPlay ? "play" : "pause"));
  AppControls::setHint(playButton_, showPlay ? tr("Play") : tr("Pause"));
}

void MainWindow::togglePlayback() {
  if (showingImageList_ || playback_.isStepping()) return;
  if (playlistPanel_ && playlistPanel_->isAncestorOf(focusWidget())) videoStack_->setFocus();
  if (playback_.isStarting()) {
    playback_.togglePendingPause();
    return;
  }
  if (playback_.isPreview() || !engine_.isReady()) {
    playCurrent();
  } else {
    engine_.togglePause();
  }
}

void MainWindow::stopPlayback() {
  playback_.stop();
  if (!selectedVideoFile().isEmpty()) showPausedVideoFrameAt(0);
  updatePlayButton(true);
  positionSlider_->setValue(0);
  yuvWidget_->clearFrame();
  showControlsTemporarily();
}

VideoEngine::RenderMode MainWindow::selectedRenderMode() const {
  return nativeRenderer_ || !openGlAvailable_ ? VideoEngine::RenderMode::NativeWindow
                                              : VideoEngine::RenderMode::OpenGL;
}

void MainWindow::loadCurrent(qint64 timeMs) {
  const int index = playlistModel_->currentIndex();
  const auto file = selectedVideoFile();
  if (file.isEmpty()) return;
  setVideoTimeline(timeMs, playlistModel_->durationAt(index));
  videoStack_->setCurrentWidget(videoPreviewWidget_);
  yuvWidget_->clearFrame();
  layoutControls();
  const auto mode = selectedRenderMode();
  const WId id = mode == VideoEngine::RenderMode::NativeWindow ? nativeWidget_->winId() : 0;
  playback_.start(timeMs, mode, id, volumeSlider_->value(), subtitles_.value(file));
  setVideoTitle(file);
  if (playlistPanel_) playlistPanel_->scrollToCurrent();
}

void MainWindow::applyPlaybackSettings() {
  const auto& prefs = (previewOwner_ ? previewOwner_ : this)->settings_->values();
  const auto previous = selectedRenderMode();
  autoPlay_ = prefs.autoPlay;
  nativeRenderer_ = prefs.nativeRenderer;
  showFps_ = prefs.showFps;
  showVideoInfo_ = prefs.showVideoInfo;
  if (previous != selectedRenderMode()) switchRenderer();
  updateFpsVisibility();
  updateVideoInfoVisibility();
}

void MainWindow::switchRenderer() {
  if (selectedVideoFile().isEmpty() || !engine_.isReady() ||
      selectedVideoFile() != engine_.currentFile() ||
      playback_.isPausedPreview()) return;
  const qint64 time = std::max<qint64>(0, positionSlider_->value());
  if (!playback_.shouldResume()) {
    showPausedVideoFrameAt(time);
    return;
  }
  playback_.invalidatePreview();
  loadCurrent(time);
}

void MainWindow::updatePosition(qint64 timeMs, qint64 durationMs) {
  const QString engineFile = engine_.currentFile();
  const int engineIndex = playlistModel_->indexOf(engineFile);
  if (engineIndex >= 0 && durationMs > 0)
    playlistModel_->setDuration(engineIndex, durationMs);
  if (playback_.updatePosition(timeMs, durationMs)) setVideoTimeline(timeMs, durationMs);
}

void MainWindow::beginSeek() {
  playback_.beginSeek();
}

void MainWindow::finishSeek() {
  if (!playback_.isSeeking()) return;
  const auto target = positionSlider_->value();
  if (playback_.finishSeek(target))
    updateTimeLabel(target, positionSlider_->maximum());
  else
    showPausedVideoFrameAt(target);
}

void MainWindow::showVolumeSlider() {
  if (!controls_->isVisible() || !volumeSlider_->isEnabled()) return;
  hideTimelinePreview();
  volumeHideTimer_->stop();
  volumeSlider_->show();
  volumeSlider_->raise();
}

void MainWindow::updateVolume(int value) {
  engine_.setVolume(value);
  muteButton_->setIcon(AppIcons::get(value == 0 ? "volume-off" : "volume"));
  AppControls::setHint(muteButton_, value == 0 ? tr("Unmute") : tr("Mute"));
  if (!restoringSettings_ && isVisible()) {
    showVolumeNotice(value);
    scheduleSaveSettings();
  }
}

QString MainWindow::selectedVideoFile() const {
  if (showingImageList_ || !playlistModel_) return {};
  return playlistModel_->fileAt(playlistModel_->currentIndex());
}
