#include "MainWindow.h"

#include "media/MediaTypes.h"
#include "media/library/LibraryController.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/player/YuvOpenGLWidget.h"
#include "media/viewer/ImageViewerWindow.h"

#include <QAction>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QPersistentModelIndex>
#include <QPropertyAnimation>
#include <QStackedWidget>
#include <QTimer>

#include <algorithm>
#include <functional>

void MainWindow::connectPlaylistSignals() {
  connect(playlistModel_, &PlaylistModel::currentIndexChanged, this, [this] {
    syncControlAvailability();
    updateVideoInfoVisibility();
    if (playlistPanel_ && playlistPanel_->isVisible()) playlistPanel_->scrollToCurrent();
    if (!restoringSettings_) scheduleSaveSettings();
  });
  const auto persistPlaylist = [this] {
    if (!restoringSettings_) scheduleSaveSettings();
  };
  connect(playlistModel_, &QAbstractItemModel::rowsInserted, this, persistPlaylist);
  connect(playlistModel_, &QAbstractItemModel::rowsRemoved, this, persistPlaylist);
  connect(playlistModel_, &QAbstractItemModel::rowsMoved, this, persistPlaylist);
  connect(playlistModel_, &QAbstractItemModel::modelReset, this, persistPlaylist);
  connect(playlistModel_, &QAbstractItemModel::rowsInserted, this,
          &MainWindow::requestVideoDurations);
  if (playlistPanel_) connectLibrarySignals();
}

void MainWindow::connectLibrarySignals() {
  connect(library_, &LibraryController::batchAdded, this, [this](bool images, int first, bool select) {
    syncControlAvailability();
    if (select) {
      if (images) showImageIndex(first);
      else playPlaylistIndex(first, autoPlay_);
    } else if (playlistPanel_->isVisible() && showingImageList_ == images) {
      playlistPanel_->scrollToCurrent();
    }
  });
  connect(playlistPanel_, &PlaylistPanel::addFilesRequested, this, &MainWindow::openFiles);
  connect(playlistPanel_, &PlaylistPanel::addFolderRequested, this, &MainWindow::addFolder);
  connect(playlistPanel_, &PlaylistPanel::openInNewWindowRequested,
          this, &MainWindow::openIndependentPreview);
  connect(playlistPanel_, &PlaylistPanel::extractTextRequested, this,
          [this](const QString& file) { openImagePreview(file, this, true); });
#ifdef ASTER_SPEECH
  connect(playlistPanel_, &PlaylistPanel::transcribeRequested, this, &MainWindow::openTranscription);
#endif
  connect(playlistPanel_, &PlaylistPanel::previewRequested,
          this, &MainWindow::previewVideoIndex);
  connect(playlistPanel_, &PlaylistPanel::playRequested, this, [this](int row) {
    if (showingImageList_) return showImageIndex(row);
    playPlaylistIndex(row);
    videoStack_->setFocus();
  });
  connect(playlistPanel_, &PlaylistPanel::removeRequested, this, &MainWindow::removePlaylistItems);
  connect(playlistPanel_, &PlaylistPanel::clearRequested, this, [this] {
    if (showingImageList_) imageModel_->clear(); else clearPlaylist();
  });
  connect(playlistPanel_, &PlaylistPanel::closeRequested, this, &MainWindow::togglePlaylistPanel);
  connect(playlistPanel_, &PlaylistPanel::playModeChanged, this, [this](int mode) {
    playMode_ = static_cast<PlayMode>(std::clamp(mode, 0, int(PlayMode::Shuffle)));
    if (!restoringSettings_) scheduleSaveSettings();
  });
  connect(playlistPanel_, &PlaylistPanel::favoriteChanged,
          this, &MainWindow::scheduleSaveSettings);
  connect(playlistPanel_, &PlaylistPanel::listModeRequested, this, &MainWindow::setListMode);
  connect(imageViewer_, &ImageViewerWindow::openImagesRequested, this,
          [this](const QStringList& files) { addToImageList(files, true); });
  connect(imageViewer_, &ImageViewerWindow::mediaListRequested,
          this, &MainWindow::togglePlaylistPanel);
  connect(imageViewer_, &ImageViewerWindow::pasteImageRequested, this, &MainWindow::pasteImageForOcr);
  connect(imageViewer_, &ImageViewerWindow::historyRequested, this, &MainWindow::showClipboardHistory);
  connect(imageViewer_, &ImageViewerWindow::navigate, this, [this](int offset) {
    if (!showingImageList_) return;
    const int index = playlistPanel_->browsePosition(imageModel_->currentIndex());
    const int target = index < 0 && offset < 0 ? playlistPanel_->browseCount() - 1 : index + offset;
    const int next = playlistPanel_->sourceRowAt(target);
    if (next >= 0) showImageIndex(next);
  });
  connect(playlistPanel_, &PlaylistPanel::browseChanged, this, [this] {
    syncControlAvailability();
    // rowsRemoved is delivered before PlaylistModel has chosen a replacement.
    QTimer::singleShot(0, this, &MainWindow::syncImageView);
  });
  connect(imageModel_, &PlaylistModel::currentIndexChanged, this, [this] {
    if (playlistPanel_->isVisible() && showingImageList_) {
      playlistPanel_->scrollToCurrent();
    }
    if (!restoringSettings_) scheduleSaveSettings();
  });
  const auto persistImages = [this] {
    if (!restoringSettings_) scheduleSaveSettings();
    QTimer::singleShot(0, this, &MainWindow::syncImageView);
  };
  connect(imageModel_, &QAbstractItemModel::rowsInserted, this, persistImages);
  connect(imageModel_, &QAbstractItemModel::rowsRemoved, this, persistImages);
  connect(imageModel_, &QAbstractItemModel::rowsMoved, this, persistImages);
  connect(imageModel_, &QAbstractItemModel::modelReset, this, persistImages);
}

void MainWindow::openMediaFiles(const QStringList& files) {
  startupSelectionPending_ = false;
#ifdef ASTER_SPEECH
  constexpr bool acceptAudio = true;
#else
  constexpr bool acceptAudio = false;
#endif
  const auto input = LibraryController::classify(files, acceptAudio);
  if (!input.videos.isEmpty()) addToPlaylist(input.videos, true);
  if (!input.subtitle.isEmpty()) loadSubtitle(input.subtitle);
  if (!input.images.isEmpty()) addToImageList(input.images, true);
#ifdef ASTER_SPEECH
  if (input.audio.size() > 1)
    showRecordNotice(tr("Transcription opens one audio file at a time."));
  if (!input.audio.isEmpty()) openTranscription(input.audio.first());
#endif
  // Do not let a later scan steal focus from files opened in the same request.
  const bool showFirst = input.videos.isEmpty() && input.images.isEmpty() && input.subtitle.isEmpty();
  for (const auto& directory : input.directories) {
    library_->scanFolder(directory, false, showFirst && playlistModel_->rowCount() == 0);
    library_->scanFolder(directory, true, showFirst && imageModel_->rowCount() == 0);
  }
}

void MainWindow::openFiles() {
  const auto video = MediaTypes::videoPatterns();
  const auto image = MediaTypes::imagePatterns();
  QString all = video + " " + image;
  QStringList filters = {tr("Video files (%1)").arg(video), tr("Image files (%1)").arg(image)};
#ifdef ASTER_SPEECH
  all += " " + MediaTypes::audioPatterns();
  filters << tr("Audio for transcription (%1)").arg(MediaTypes::audioPatterns());
#endif
  filters.prepend(tr("Media files (%1)").arg(all));
  filters << tr("All files (*)");
  const QStringList files = QFileDialog::getOpenFileNames(
      this, tr("Open media"), QString(), filters.join(";;"));
  if (!files.isEmpty()) openMediaFiles(files);
}

void MainWindow::openImages(const QStringList& files) {
  addToImageList(files, true);
}

void MainWindow::addFolder() {
  const QString directory = QFileDialog::getExistingDirectory(
      this, showingImageList_ ? tr("Add image folder") : tr("Add video folder"));
  if (directory.isEmpty()) return;
  const auto* model = showingImageList_ ? imageModel_ : playlistModel_;
  library_->scanFolder(directory, showingImageList_, model->rowCount() == 0);
}

void MainWindow::addToPlaylist(const QStringList& files, bool playFirstAdded) {
  const int first = library_->addFiles(files, false);
  if (first < 0) return;
  syncControlAvailability();
  if (playFirstAdded) {
    playPlaylistIndex(first, autoPlay_);
    playlistPanel_->revealFile(playlistModel_->fileAt(first));
    videoStack_->setFocus();
  } else {
    playlistPanel_->scrollToCurrent();
  }
}

void MainWindow::addToImageList(const QStringList& files, bool showFirstAdded) {
  const int first = library_->addFiles(files, true);
  if (first < 0) return;
  if (showFirstAdded) {
    showImageIndex(first);
    playlistPanel_->revealFile(imageModel_->fileAt(first));
  }
  else if (showingImageList_) playlistPanel_->scrollToCurrent();
}

void MainWindow::showImageIndex(int index) {
  if (index < 0 || index >= imageModel_->rowCount()) return;
  const bool switchingFromVideoList = !showingImageList_;
  const QString file = imageModel_->fileAt(index);
  if (!QFileInfo::exists(file)) {
    removePlaylistItems({imageModel_->index(index)});
    if (imageModel_->rowCount() == 0 && showingImageList_) showEmptyMediaState();
    showRecordNotice(tr("Removed missing image: %1").arg(QFileInfo(file).fileName()));
    return;
  }
  if (!showingImage_) playback_.suspendForImage();
  showingImage_ = true;
  hideTimelinePreview();
  imageModel_->setCurrentIndex(index);
  if (switchingFromVideoList) activateList(true);
  openPreviewAction_->setEnabled(true);
  syncImageView();
  videoStack_->setCurrentWidget(imageViewer_);
  // On the first page switch QGraphicsView can still hold its hidden-page
  // viewport size. Fit after QStackedWidget has assigned the final geometry,
  // preserving the image's aspect ratio from the very first display.
  QTimer::singleShot(0, imageViewer_, &ImageViewerWindow::fitImage);
  controlsHideTimer_->stop();
  controlsAnimation_->stop();
  controlsOpacity_->setOpacity(0.0);
  controls_->hide();
}

void MainWindow::syncImageView() {
  if (restoringSettings_ || !showingImageList_ || !showingImage_) return;
  const int row = imageModel_->currentIndex();
  if (row < 0) {
    imageViewer_->clearImage();
    showEmptyMediaState();
    return;
  }
  const QString file = imageModel_->fileAt(row);
  imageViewer_->showImage(file, playlistPanel_->browsePosition(row), playlistPanel_->browseCount());
  setWindowTitle(tr("%1 — AsterViewX Image Viewer").arg(QFileInfo(file).fileName()));
}

void MainWindow::activateList(bool images) {
  showingImageList_ = images;
  updateFpsVisibility();
  updateVideoInfoVisibility();
  if (!playlistPanel_) {
    syncControlAvailability();
    return;
  }
  playlistPanel_->setModel(images ? imageModel_ : playlistModel_);
  playlistPanel_->setImageListActive(images);
  if (playlistPanel_->isVisible()) playlistPanel_->scrollToCurrent();
  syncControlAvailability();
  QTimer::singleShot(0, this, &MainWindow::layoutControls);
}

void MainWindow::setListMode(bool images) {
  activateList(images);
  if (images && imageModel_->currentIndex() >= 0) {
    showImageIndex(imageModel_->currentIndex());
  } else if (!images && playlistModel_->currentIndex() >= 0) {
    previewVideoIndex(playlistModel_->currentIndex());
  } else {
    showEmptyMediaState();
  }
}

void MainWindow::showEmptyMediaState() {
  playback_.close();
  yuvWidget_->clearFrame();
  showingImage_ = false;
  hideTimelinePreview();
  videoStack_->setCurrentWidget(emptyMediaWidget_);
  controlsHideTimer_->stop();
  controlsAnimation_->stop();
  controlsOpacity_->setOpacity(0.0);
  controls_->hide();
  positionSlider_->setRange(0, 1000);
  positionSlider_->setValue(0);
  timeLabel_->setText(QStringLiteral("00:00 / 00:00"));
  setWindowTitle(tr("AsterViewX"));
  syncControlAvailability();
}

void MainWindow::removePlaylistItems(const QModelIndexList& indexes) {
  if (indexes.isEmpty()) return;
  const bool images = indexes.first().model() == imageModel_;
  PlaylistModel* model = images ? imageModel_ : playlistModel_;
  const int selected = model->currentIndex();
  QSet<int> rows;
  bool removesPlaying = false;
  for (const QModelIndex& index : indexes) {
    if (!index.isValid() || index.model() != model) continue;
    rows << index.row();
    removesPlaying |= !images && model->fileAt(index.row()) == engine_.currentFile();
  }
  if (rows.isEmpty()) return;

  QPersistentModelIndex replacement;
  if (playlistPanel_ && images == showingImageList_)
    replacement = playlistPanel_->replacementForRemoval(rows);
  const bool playing = !images && engine_.isPlaying();
  auto descending = rows.values();
  std::sort(descending.begin(), descending.end(), std::greater<int>());
  for (int row : descending) model->removeRow(row);
  if (replacement.isValid()) model->setCurrentIndex(replacement.row());
  if (images) {
    syncImageView();
    return;
  }
  if (removesPlaying) {
    playback_.close();
    yuvWidget_->clearFrame();
  }
  if (rows.contains(selected) && !showingImageList_) {
    playback_.invalidatePreview();
    const int current = model->currentIndex();
    // Do not recursively remove every unavailable file on a disconnected
    // drive, or automatically play something outside the visible group.
    if (current < 0 || !QFileInfo(model->fileAt(current)).isFile()) {
      showEmptyMediaState();
    } else {
      playPlaylistIndex(current, playing && replacement.isValid());
    }
  }
  syncControlAvailability();
}

void MainWindow::clearPlaylist() {
  if (playlistModel_->rowCount() == 0) return;
  playlistModel_->clear();
  playback_.setPositions({});
  showEmptyMediaState();
}

void MainWindow::togglePlaylistPanel() {
  const bool visible = !playlistPanel_->isVisible();
  playlistPanel_->setVisible(visible);
  playlistSeparator_->setVisible(visible);
  updatePlaylistPanelMinimumWidth();
  if (playlistPanel_->isVisible()) {
    playlistPanel_->scrollToCurrent();
    playlistPanel_->refreshThumbnails();
  }
  QTimer::singleShot(0, this, &MainWindow::layoutControls);
  saveSettings();
}

void MainWindow::updatePlaylistPanelMinimumWidth() {
  const bool open = !playlistPanel_->isHidden();
  const int panelWidth = open ? playlistPanel_->minimumWidth() + playlistSeparator_->width() : 0;
  setMinimumWidth(collapsedMinimumWidth_ + panelWidth);
}
