#include "MainWindow.h"

#include "app/settings/AppSettings.h"
#include "clipboard/ClipboardDialog.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/viewer/PinnedScreenshot.h"

#include <QAction>
#include <QApplication>
#include <QImage>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSystemTrayIcon>
#include <QTimer>

void MainWindow::connectCaptureSignals() {
  connect(&capture_, &CaptureController::screenshotSaved, this,
          [this](const QString& path, bool copied) {
            imageModel_->prependFiles({path}, false, true);
            showRecordNotice(copied ? tr("Screenshot saved and copied to clipboard")
                                    : tr("Screenshot saved"));
          });
  connect(&capture_, &CaptureController::ocrRequested, this,
          [this](const QImage& image) { openSnapshot(image, tr("Screenshot")); });
  connect(&capture_, &CaptureController::pinRequested, this, &MainWindow::pinImage);
  connect(&capture_, &CaptureController::colorCopied, this,
          [this](const QString& hex) { showRecordNotice(tr("Color copied: %1").arg(hex)); });
  connect(&capture_, &CaptureController::locationsChanged,
          playlistPanel_, &PlaylistPanel::setCaptureDirectories);
  connect(&capture_, &CaptureController::recordingStarting, this, [this](bool hideWindow) {
    recordingWasFullScreen_ = isFullScreen();
    restoreWindowAfterRecording_ = hideWindow && isVisible();
    if (restoreWindowAfterRecording_) hide();
  });
  connect(&capture_, &CaptureController::recordingStartFailed,
          this, &MainWindow::restoreRecordingControls);
  connect(&capture_, &CaptureController::stopRequested, this, &MainWindow::stopScreenRecording);
  connect(&screenRecorder_, &ScreenRecorderService::recordingStarted, this, [this] {
    homeRecordButton_->setText(tr("Stop screen recording"));
  });
  connect(&capture_, &CaptureController::recordingSaved, this,
          [this](const QString& path, bool gif) {
            restoreRecordingControls();
            if (gif) {
              imageModel_->prependFiles({path}, false, true);
              showRecordNotice(tr("GIF saved: %1").arg(path));
            } else {
              addToPlaylist({path}, !closeWhenSaved_ && (!tray_ || (isVisible() && !isMinimized())));
              showRecordNotice(tr("Recording saved: %1").arg(path));
            }
          });
  connect(&screenRecorder_, &ScreenRecorderService::recordingCancelled,
          this, &MainWindow::restoreRecordingControls);
  connect(&screenRecorder_, &ScreenRecorderService::recordingFailed, this,
          [this](const QString& message) {
            const bool wasClosing = closeWhenSaved_;
            quitting_ = closeWhenSaved_ = false;
            restoreRecordingControls();
            if (wasClosing) showPlayer();
            QMessageBox::warning(this, tr("Screen recording"), message);
          });
}

void MainWindow::recordScreenArea() {
  if (QApplication::activeModalWidget() || quitting_ || closeWhenSaved_) return;
  if (screenRecorder_.isActive()) {
    stopScreenRecording();
    return;
  }
  if (capture_.selecting()) return;
  if (historyDialog_) historyDialog_->hide();
  capture_.configureRecording();
}

void MainWindow::takeScreenShot() {
  if (QApplication::activeModalWidget() || quitting_ || closeWhenSaved_) return;
  if (capture_.busy()) return;
  // Only wait for a transient menu or clipboard popup to disappear. The
  // player itself stays in the desktop snapshot, wherever the user left it.
  const bool dismissingPopup = qobject_cast<QAction*>(sender()) ||
                              (historyDialog_ && historyDialog_->isVisible());
  if (historyDialog_) historyDialog_->hide();
#ifdef Q_OS_MACOS
  QString error;
  if (QGuiApplication::platformName() == QStringLiteral("cocoa") &&
      !screenRecorder_.requestScreenRecordingPermission(&error)) {
    QMessageBox::warning(this, tr("Screenshot"), error);
    return;
  }
#endif

  capture_.scheduleScreenshot(dismissingPopup, settings_->values().screenshotUnit);
}

void MainWindow::stopScreenRecording() {
  if (!screenRecorder_.isActive()) return;
  capture_.cancelSelection();
  homeRecordButton_->setEnabled(false);
  screenRecorder_.stop();
  updateTray();
}

void MainWindow::restoreRecordingControls() {
  capture_.cancelSelection();
  homeRecordButton_->setEnabled(true);
  homeRecordButton_->setText(tr("Record screen"));
  if (restoreWindowAfterRecording_ && !closeWhenSaved_) {
    recordingWasFullScreen_ ? showFullScreen() : showNormal();
    raise();
    activateWindow();
    restoreWindowAfterRecording_ = false;
  }
  if (closeWhenSaved_) QTimer::singleShot(0, this, &QWidget::close);
}

void MainWindow::pinImage(const QImage& image, const QRect& geometry) {
  // Keep pins independent when the player minimizes or closes to the tray.
  auto* pin = new PinnedScreenshot(image, geometry);
  connect(pin, &PinnedScreenshot::extractTextRequested, this,
          [this, image, pin] { openSnapshot(image, tr("Screenshot"), pin); });
  connect(this, &QObject::destroyed, pin, &QWidget::close);
  pin->show();
  pin->raise();
  pin->activateWindow();
}

void MainWindow::showRecordNotice(const QString& text) {
  if (quitting_ || closeWhenSaved_) return;
  if ((!isVisible() || isMinimized()) && trayAvailable() && QSystemTrayIcon::supportsMessages()) {
    tray_->showMessage("AsterViewX", text, QSystemTrayIcon::Information, 3500);
    return;
  }
  recordNotice_->setText(text);
  recordNotice_->adjustSize();
  recordNotice_->show();
  layoutNotices();
  recordNoticeTimer_->start();
}
