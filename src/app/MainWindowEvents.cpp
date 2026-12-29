#include "MainWindow.h"

#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/player/VideoStill.h"
#include "media/player/YuvOpenGLWidget.h"
#include "media/viewer/ImageViewerWindow.h"
#ifdef Q_OS_WIN
#include "ui/menu/MenuPosition.h"
#endif

#include <QApplication>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QUrl>

#include <algorithm>

void MainWindow::resizeEvent(QResizeEvent* event) {
  CommonWindow::resizeEvent(event);
  // The root layout updates videoStack_ after the top-level resize event.
  // Defer until then; calculating inside buildUi() only sees the 640px
  // minimum window size and leaves the toolbar permanently compressed.
  QTimer::singleShot(0, this, &MainWindow::layoutControls);
}

void MainWindow::showEvent(QShowEvent* event) {
  CommonWindow::showEvent(event);
  // macOS applies the restored native window geometry during the first show.
  QTimer::singleShot(0, this, &MainWindow::layoutControls);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
  if (!event->mimeData()->hasUrls()) return;
  event->acceptProposedAction();
  if (emptyMediaWidget_->isVisible()) setDropHighlight(true);
}

void MainWindow::setDropHighlight(bool active) {
  if (emptyMediaWidget_->property("dragActive").toBool() == active) return;
  emptyMediaWidget_->setProperty("dragActive", active);
  emptyMediaWidget_->style()->unpolish(emptyMediaWidget_);
  emptyMediaWidget_->style()->polish(emptyMediaWidget_);
  emptyMediaWidget_->update();
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent* event) {
  setDropHighlight(false);
  CommonWindow::dragLeaveEvent(event);
}

void MainWindow::dropEvent(QDropEvent* event) {
  setDropHighlight(false);
  QStringList files;
  for (const QUrl& url : event->mimeData()->urls()) {
    if (!url.isLocalFile()) continue;
    files << url.toLocalFile();
  }
  if (!files.isEmpty()) {
    openMediaFiles(files);
    event->acceptProposedAction();
  }
}

void MainWindow::keyPressEvent(QKeyEvent* event) {
  if (showingImage_) {
    if (event->key() == Qt::Key_Left) { imageViewer_->previousImage(); return; }
    if (event->key() == Qt::Key_Right) { imageViewer_->nextImage(); return; }
  }
  switch (event->key()) {
    case Qt::Key_Space: togglePlayback(); return;
    case Qt::Key_F10: engine_.toggleMute(); volumeSlider_->setValue(engine_.volume()); return;
    case Qt::Key_F11: volumeSlider_->setValue(std::max(0, volumeSlider_->value() - 10)); return;
    case Qt::Key_F12: volumeSlider_->setValue(std::min(100, volumeSlider_->value() + 10)); return;
    case Qt::Key_Escape:
      if (isFullScreen()) { toggleFullScreen(); return; }
      if (previewOwner_) { close(); return; }
      break;
    default: break;
  }
  CommonWindow::keyPressEvent(event);
}

bool MainWindow::handlePlaybackArrow(QWidget* target, const QKeyEvent* event) {
  // Qt also marks the standard arrow keys as keypad keys on macOS.
  if ((event->modifiers() & ~Qt::KeypadModifier) || selectedVideoFile().isEmpty() ||
      videoStack_->currentWidget() == emptyMediaWidget_) return false;
  // An unused key can bubble from the library's search box to its parent.
  if (playlistPanel_ && (playlistPanel_->isAncestorOf(target) ||
                         playlistPanel_->isAncestorOf(focusWidget()))) return false;

  switch (event->key()) {
    case Qt::Key_Left: seekBy(-kSeekStepMs); return true;
    case Qt::Key_Right: seekBy(kSeekStepMs); return true;
    case Qt::Key_Up:
    case Qt::Key_Down: {
      if (target == muteButton_) {
        showVolumeSlider();
        volumeHideTimer_->start(900);
      }
      const int previous = volumeSlider_->value();
      volumeSlider_->setValue(previous + (event->key() == Qt::Key_Up ? 5 : -5));
      if (volumeSlider_->value() == previous && isVisible()) showVolumeNotice(previous);
      return true;
    }
    default: return false;
  }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
#ifdef Q_OS_WIN
  // The primary player also sees menus from previews and Qt text editors.
  if (!previewOwner_ && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
    if (auto* menu = qobject_cast<QMenu*>(watched))
      MenuPosition::visibilityChanged(menu, tray_, event->type() == QEvent::Show);
  }
#endif
  // macOS may send an open-document event directly to an existing app
  // instead of starting a second process with the file on its command line.
  if (watched == qApp && !previewOwner_ && event->type() == QEvent::FileOpen) {
    const auto file = static_cast<QFileOpenEvent*>(event)->file();
    if (!file.isEmpty()) {
      handleLaunchRequest({QFileInfo(file).absoluteFilePath()});
      return true;
    }
  }
  auto* eventWidget = qobject_cast<QWidget*>(watched);
  const bool eventInsideWindow = eventWidget && eventWidget->window() == this;
  // Handle arrows before the focused slider or button consumes them.
  if (eventInsideWindow && event->type() == QEvent::KeyPress &&
      handlePlaybackArrow(eventWidget, static_cast<QKeyEvent*>(event))) return true;
  if (eventInsideWindow && event->type() == QEvent::ShortcutOverride &&
      qobject_cast<QLineEdit*>(eventWidget)) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (!(key->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier))) {
      event->accept();
      return true;
    }
  }
  if (eventInsideWindow &&
      (event->type() == QEvent::MouseMove || event->type() == QEvent::Enter)) {
    showControlsTemporarily();
  }

  if ((watched == controls_ && event->type() == QEvent::Hide) ||
      (watched == this && event->type() == QEvent::WindowDeactivate)) {
    positionSlider_->setSliderDown(false);
    volumeHideTimer_->stop();
    volumeSlider_->setSliderDown(false);
    volumeSlider_->hide();
  }
  if (watched == muteButton_ || watched == volumeSlider_) {
    if (event->type() == QEvent::Enter) showVolumeSlider();
    if (event->type() == QEvent::Leave) volumeHideTimer_->start(220);
    if (watched == muteButton_ && event->type() == QEvent::Wheel && muteButton_->isEnabled()) {
      showVolumeSlider();
      QCoreApplication::sendEvent(volumeSlider_, event);
      return true;
    }
  }
  if (watched == positionSlider_) {
    if (event->type() == QEvent::Enter && !volumeSlider_->isSliderDown()) volumeSlider_->hide();
    if (event->type() == QEvent::Leave || event->type() == QEvent::Hide)
      hideTimelinePreview();
  }

  // The control bar overlays the video surface. Consume clicks on its empty
  // background so they cannot bubble to videoStack_ and unexpectedly toggle
  // playback; child buttons and sliders continue to receive their own events.
  if (watched == controls_ &&
      (event->type() == QEvent::MouseButtonPress ||
       event->type() == QEvent::MouseButtonRelease ||
       event->type() == QEvent::MouseButtonDblClick)) {
    return true;
  }

  if (watched == videoStack_ || watched == yuvWidget_ ||
      watched == videoPreviewWidget_ || watched == nativeWidget_) {
    if (watched == videoStack_ &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
      // QStackedWidget updates child geometries while processing its own
      // resize/show event. Queue the calculation to run after that update.
      QTimer::singleShot(0, this, &MainWindow::layoutControls);
    }
    if (event->type() == QEvent::MouseButtonRelease) {
      auto* mouse = static_cast<QMouseEvent*>(event);
      const int currentIndex = playlistModel_->currentIndex();
      const bool hasSelectedVideo = !showingImageList_ && currentIndex >= 0;
      if (mouse->button() == Qt::LeftButton &&
          (engine_.isReady() || hasSelectedVideo)) {
        togglePlayback();
        return true;
      }
    }
  }
  return CommonWindow::eventFilter(watched, event);
}
