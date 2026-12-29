#include "MainWindow.h"

#include "base/FileUtils.h"
#include "media/ImageExport.h"
#include "media/MediaTypes.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/player/VideoStill.h"
#include "media/player/YuvOpenGLWidget.h"
#include "ui/AppIcons.h"
#include "ui/menu/AppMenu.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QStackedWidget>
#include <QUrl>

#include <algorithm>

void MainWindow::showVideoMenu(const QPoint& position) {
  QWidget* source = qobject_cast<QWidget*>(sender());
  showVideoMenuAtGlobal((source ? source : videoStack_)->mapToGlobal(position));
}

void MainWindow::showVideoMenuAtGlobal(const QPoint& globalPosition) {
  AppMenu menu(this);
  populateVideoMenu(menu);
  menu.exec(globalPosition);
}

void MainWindow::populateVideoMenu(AppMenu& menu) {
  const bool hasVideo = !selectedVideoFile().isEmpty();
  if (hasVideo) {
    menu.addAction(playButton_->icon(), tr("Play / Pause\tSpace"), this, &MainWindow::togglePlayback);
    menu.addAction(AppIcons::get("stop"), tr("Stop"), this, &MainWindow::stopPlayback);
    menu.addSeparator();
    addPlaybackMenus(menu);
    menu.addSeparator();
    auto* video = menu.addSubmenu(tr("Current video"));
    const bool hasFrame = canCaptureVideoFrame();
    video->addAction(tr("Capture to clipboard"), this, &MainWindow::takeSnapshotToClipboard)
        ->setEnabled(hasFrame);
    video->addAction(tr("Save snapshot…"), this, &MainWindow::saveSnapshot)->setEnabled(hasFrame);
    video->addAction(AppIcons::get("ocr"), tr("Extract text from frame"), this, [this] {
      const auto image = currentVideoFrame();
      if (image.isNull()) return showRecordNotice(tr("Frame not ready"));
      openSnapshot(image, tr("Video frame"));
    })->setEnabled(hasFrame);
#ifdef ASTER_SPEECH
    video->addAction(transcribeAction_);
#endif
    video->addSeparator();
    video->addAction(tr("Copy video file"), this, &MainWindow::copyCurrentFile);
    video->addAction(tr("Save video as…"), this, &MainWindow::saveCurrentFileAs);
    video->addAction(tr("Open with system player"), this, &MainWindow::openWithSystemPlayer);
    menu.addAction(openPreviewAction_);
  }
  if (!previewOwner_) {
    const auto openKey = QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText);
    menu.addAction(AppIcons::get("folder"), tr("Open media…\t%1").arg(openKey),
                   this, &MainWindow::openFiles);
#ifdef ASTER_FILE_SEARCH
    menu.addAction(fileSearchAction_);
#endif
    auto* library = menu.addAction(tr("Media list"), this, &MainWindow::togglePlaylistPanel);
    library->setCheckable(true);
    library->setChecked(!playlistPanel_->isHidden());
  }
  if (hasVideo || isFullScreen()) {
    menu.addSeparator();
    const bool full = isFullScreen();
    menu.addAction(AppIcons::get(full ? "exit-fullscreen" : "fullscreen"),
                   full ? tr("Exit full screen") : tr("Full screen"), this, &MainWindow::toggleFullScreen);
  }
}

void MainWindow::addPlaybackMenus(AppMenu& menu) {
  menu.addMenu(playbackRateMenu_);
  const QString media = selectedVideoFile();
  auto* seek = menu.addSubmenu(tr("Jump"));
  seek->setEnabled(!media.isEmpty());
  seek->addAction(tr("Previous frame\tD"), this, [this] { stepVideoFrame(true); });
  seek->addAction(tr("Next frame\tF"), this, [this] { stepVideoFrame(false); });
  seek->addSeparator();
  seek->addAction(tr("Back 5 seconds\t←"), this, [this] { seekBy(-kSeekStepMs); });
  seek->addAction(tr("Forward 5 seconds\t→"), this, [this] { seekBy(kSeekStepMs); });
  seek->addAction(tr("Back 10 seconds\tShift+←"), this, [this] { seekBy(-10000); });
  seek->addAction(tr("Forward 10 seconds\tShift+→"), this, [this] { seekBy(10000); });
  if (playlistPanel_ && (playlistPanel_->browseCount() > 1 ||
      (playlistPanel_->browseCount() == 1 && playlistPanel_->browsePosition(playlistModel_->currentIndex()) < 0))) {
    seek->addSeparator();
    seek->addAction(tr("Previous video"), this, &MainWindow::previousMedia);
    seek->addAction(tr("Next video"), this, &MainWindow::nextMedia);
  }
  using TrackType = VideoEngine::TrackType;
  for (const auto type : {TrackType::Audio, TrackType::Subtitle}) {
    const bool subtitles = type == TrackType::Subtitle;
    const auto available = !media.isEmpty() && media == engine_.currentFile()
                               ? engine_.tracks(type) : QVector<VideoEngine::Track>{};
    // VLC can return just the "Off" entry before the decoder has found a track.
    const bool hasTracks = std::any_of(available.cbegin(), available.cend(),
                                      [](const VideoEngine::Track& track) { return track.id >= 0; });
    if (!subtitles && !hasTracks) continue;
    auto* tracks = menu.addSubmenu(subtitles ? tr("Subtitles") : tr("Audio track"));
    tracks->setEnabled(!media.isEmpty());
    if (hasTracks) {
      const int selected = engine_.selectedTrack(type);
      for (const auto& track : available) {
        QAction* action = tracks->addAction(track.label);
        action->setCheckable(true);
        action->setChecked(selected == track.id);
        connect(action, &QAction::triggered, this, [this, type, id = track.id, media] {
          if (media != selectedVideoFile() || media != engine_.currentFile()) return;
          if (!engine_.selectTrack(type, id)) showRecordNotice(tr("Track unavailable"));
          else if (type == TrackType::Subtitle && id < 0) subtitles_.remove(media);
        });
      }
    }
    if (subtitles) {
      if (hasTracks) tracks->addSeparator();
      tracks->addAction(tr("Load subtitle file…"), this, [this, media] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Load subtitle"),
            QFileInfo(media).absolutePath(), tr("Subtitles (%1)").arg(MediaTypes::subtitlePatterns()));
        if (media == selectedVideoFile()) loadSubtitle(path);
      });
    }
  }
}

void MainWindow::updatePlaybackRateControls() {
  const float rate = engine_.playbackRate();
  playbackRateMenu_->setTitle(tr("Playback speed · %1×").arg(rate));
  for (auto* action : playbackRateMenu_->actions())
    action->setChecked(qFuzzyCompare(action->data().toFloat(), rate));
}

void MainWindow::loadSubtitle(const QString& file) {
  const QString media = selectedVideoFile();
  if (media.isEmpty()) return showRecordNotice(tr("Select a video first"));
  if (file.isEmpty()) return;
  if (!QFileInfo(file).isFile() ||
      (engine_.currentFile() == media && !engine_.addSubtitle(file))) {
    showRecordNotice(tr("Unable to load the subtitle"));
    return;
  }
  subtitles_.insert(media, file);
  showRecordNotice(tr("Subtitle: %1").arg(QFileInfo(file).fileName()));
}

bool MainWindow::canCaptureVideoFrame() const {
  const QString path = selectedVideoFile();
  if (path.isEmpty() || playback_.isStepping() || playback_.hasPendingSeek()) return false;
  if (playback_.isPreview())
    return playback_.hasPreview(path) && !videoPreviewWidget_->image().isNull();
  if (!playback_.hasStarted() || engine_.currentFile() != path) return false;
  if (engine_.renderMode() == VideoEngine::RenderMode::NativeWindow) return true;
  const auto frame = yuvWidget_->currentFrame();
  return frame && playback_.acceptsFrame(frame->generation);
}

QImage MainWindow::currentVideoFrame() const {
  if (!canCaptureVideoFrame()) return {};
  if (playback_.isPreview()) return videoPreviewWidget_->image();
  return engine_.renderMode() == VideoEngine::RenderMode::NativeWindow
             ? engine_.nativeSnapshot() : yuvWidget_->currentFrame()->toImage();
}

void MainWindow::takeSnapshotToClipboard() {
  const QImage frame = currentVideoFrame();
  if (frame.isNull()) return showRecordNotice(tr("Frame not ready"));
  QApplication::clipboard()->setImage(frame);
  showRecordNotice(tr("Frame copied"));
}

void MainWindow::saveSnapshot() {
  const QString original = selectedVideoFile();
  const QImage frame = currentVideoFrame();
  if (frame.isNull()) return showRecordNotice(tr("Frame not ready"));
  QString filter;
  QString destination = QFileDialog::getSaveFileName(
      this, tr("Save snapshot"), QDir::home().filePath("snapshot"),
      ImageExport::filter(), &filter);
  if (destination.isEmpty()) return;
  destination = ImageExport::destination(destination, filter);
  const QString error = ImageExport::write(frame, destination, original);
  if (!error.isEmpty()) QMessageBox::warning(this, tr("Snapshot"), error);
}

void MainWindow::copyCurrentFile() {
  const QString source = selectedVideoFile();
  if (!QFileInfo(source).isFile()) return;
  auto* mime = new QMimeData;
  mime->setUrls({QUrl::fromLocalFile(source)});
  QApplication::clipboard()->setMimeData(mime);
}

void MainWindow::saveCurrentFileAs() {
  const QString source = selectedVideoFile();
  if (source.isEmpty()) return;
  const QString destination = QFileDialog::getSaveFileName(
      this, tr("Save video as"), QDir::home().filePath(QFileInfo(source).fileName()));
  if (destination.isEmpty()) return;
  const QString error = FileUtils::copyOriginal(source, destination);
  if (!error.isEmpty()) QMessageBox::warning(this, tr("Save video"), error);
}

void MainWindow::openWithSystemPlayer() {
  const QString source = selectedVideoFile();
  if (!source.isEmpty() && !QDesktopServices::openUrl(QUrl::fromLocalFile(source)))
    showRecordNotice(tr("Unable to open with the system player"));
}
