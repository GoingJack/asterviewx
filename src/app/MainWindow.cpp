#include "MainWindow.h"

#include "app/settings/AppSettings.h"
#include "app/settings/AppSettingsDialog.h"
#include "clipboard/ClipboardDialog.h"
#include "clipboard/ClipboardHistory.h"
#include "media/PlayerSession.h"
#include "media/library/LibraryController.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/viewer/ImageViewerWindow.h"
#include "ui/controls/AppControls.h"
#ifdef ASTER_FILE_SEARCH
#include "filesearch/FileSearchDialog.h"
#endif
#ifdef ASTER_SPEECH
#include "speech/SpeechDialog.h"
#endif

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFrame>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTimer>

#include <algorithm>

MainWindow::MainWindow(QWidget* parent) : CommonWindow(parent) {
  setMinimumSize(640, 560);
  buildUi();
  connectSignals();
  setAcceptDrops(true);
  QSize initialSize(1100, 700);
  if (auto* screen = QGuiApplication::primaryScreen()) {
    // Leave space for the native frame and taskbar on scaled laptop displays.
    initialSize = initialSize.boundedTo(screen->availableGeometry().size() - QSize(32, 40));
    setMinimumHeight(std::clamp(initialSize.height(), 440, minimumHeight()));
  }
  resize(initialSize);
  setWindowTitle(tr("AsterViewX"));
  qApp->installEventFilter(this);
#ifdef Q_OS_MACOS
  // Cocoa also sends ApplicationActive on Dock reopen when already active.
  // Only the primary player should respond, never an independent preview.
  const auto canRestorePlayer = [this] {
    if (fileSearch_ && fileSearch_->isVisible() && !fileSearch_->isMinimized()) return false;
    return (!isVisible() || isMinimized()) && !quitting_ && !closeWhenSaved_ &&
           !capture_.busy() &&
           !QApplication::activeModalWidget() && !QApplication::activePopupWidget() &&
           (!historyDialog_ || !historyDialog_->isVisible() || historyDialog_->isMinimized());
  };
  connect(qApp, &QGuiApplication::applicationStateChanged, this,
          [this, canRestorePlayer](Qt::ApplicationState state) {
    // A selection or clipboard popup can close before the deferred check runs.
    if (state != Qt::ApplicationActive || !canRestorePlayer()) return;
    // Let a shortcut finish opening its own window before deciding who needs focus.
    QTimer::singleShot(0, this, [this, canRestorePlayer] {
      if (qApp->applicationState() != Qt::ApplicationActive || !canRestorePlayer()) return;
      auto* active = QApplication::activeWindow();
      if (active && active != this && active->isVisible() && !active->isMinimized()) return;
      showPlayer();
    });
  });
#endif
  restoreSettings();
  library_->restoreCaptures(CaptureController::screenshotDirectory(),
                            CaptureController::recordingDirectory(),
                            CaptureController::recordingLocations());
}

MainWindow::~MainWindow() {
  // Top-level previews have no native owner, so minimizing the library never
  // hides them. Release them before QApplication (also on session shutdown).
  qApp->removeEventFilter(this);
  delete historyDialog_;
#ifdef ASTER_FILE_SEARCH
  delete fileSearch_;
#endif
  const auto windows = previews_;
  for (auto* window : windows) delete window;
}

void MainWindow::setupAppServices() {
  settingsSaveTimer_ = new QTimer(this);
  settingsSaveTimer_->setSingleShot(true);
  settingsSaveTimer_->setInterval(350);
  connect(settingsSaveTimer_, &QTimer::timeout, this, &MainWindow::saveSettings);
  auto* openShortcut = new QShortcut(QKeySequence::Open, this);
  connect(openShortcut, &QShortcut::activated, this, &MainWindow::openFiles);
  auto* searchShortcut = new QShortcut(QKeySequence::Find, this);
  connect(searchShortcut, &QShortcut::activated, this, [this] {
    if (showingImage_ && imageViewer_->focusOcrSearch()) return;
    if (!playlistPanel_->isVisible()) togglePlaylistPanel();
    playlistPanel_->focusSearch();
  });
  connect(new QShortcut(QKeySequence::Paste, this), &QShortcut::activated,
          this, &MainWindow::pasteImageForOcr);
  settings_ = new AppSettings(this);
#ifdef ASTER_FILE_SEARCH
  // Existing user-defined global shortcuts take precedence over this local action.
  const auto bindSearch = [this] {
    const QKeySequence shortcut("Ctrl+Shift+F");
    const auto& prefs = settings_->values();
    const bool taken = shortcut == prefs.screenshot || shortcut == prefs.recording ||
                       shortcut == prefs.clipboardKey;
    fileSearchAction_->setShortcut(taken ? QKeySequence() : shortcut);
  };
  bindSearch();
  connect(settings_, &AppSettings::preferencesSaved, this, bindSearch);
#endif
  const auto data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  history_ = new ClipboardHistory(data.isEmpty() ? QString() : QDir(data).filePath("clipboard"), this);
  history_->configure(settings_->values().clipboard);
  connect(settings_, &AppSettings::preferencesSaved, this, [this] {
    history_->configure(settings_->values().clipboard);
    updateTray();
  });
  connect(settings_, &AppSettings::clipboardRequested, this, [this] { presentClipboard(true); });
  imageViewer_->bindOcrSettings(settings_);
  connect(settings_, &AppSettings::preferencesSaved, this, &MainWindow::applyPlaybackSettings);
  connect(settings_, &AppSettings::screenshotRequested, this, &MainWindow::takeScreenShot);
  connect(settings_, &AppSettings::recordingRequested, this, &MainWindow::recordScreenArea);
  if (!settings_->startupWarning().isEmpty()) {
    QTimer::singleShot(0, this, [this] { showRecordNotice(settings_->startupWarning()); });
  }
  auto* preferences = new QShortcut(QKeySequence("Ctrl+,"), this);
  connect(preferences, &QShortcut::activated, this, &MainWindow::openAppSettings);
#ifndef Q_OS_MACOS
  auto* gear = AppControls::iconButton(titleBar(), "record-settings", tr("Application settings"), 19);
  gear->setObjectName("appSettingsButton");
  gear->setToolTip(tr("Application settings") + " (" +
                   preferences->key().toString(QKeySequence::NativeText) + ")");
  connect(gear, &QPushButton::clicked, this, &MainWindow::openAppSettings);
  addTitleBarButton(gear);
#endif
}

#ifdef ASTER_FILE_SEARCH
FileSearchDialog* MainWindow::fileSearchDialog() {
  if (!fileSearch_) {
    fileSearch_ = new FileSearchDialog;
    connect(fileSearch_, &FileSearchDialog::openMedia, this, [this](const QString& path) {
      handleLaunchRequest({path});
    });
  }
  return fileSearch_;
}

void MainWindow::showFileSearch() {
  if (QApplication::activeModalWidget() || quitting_ || closeWhenSaved_ || capture_.selecting()) return;
  fileSearchDialog()->present();
}
#endif

#ifdef ASTER_SPEECH
void MainWindow::openTranscription(const QString& path) {
  // Keep the source bound to its results if playback changes underneath.
  auto* owner = previewOwner_ ? previewOwner_ : this;
  for (auto* dialog : owner->findChildren<SpeechDialog*>(QString(), Qt::FindDirectChildrenOnly)) {
    if (dialog->isVisible() && (path.isEmpty() || path == dialog->source())) {
      dialog->showAndActivate();
      return;
    }
  }
  auto* dialog = new SpeechDialog(path, owner);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->show();
}
#endif

void MainWindow::openAppSettings() {
  showSettings(false);
}

void MainWindow::showSettings(bool clipboardPage) {
  if (QApplication::activeModalWidget() || capture_.busy() || quitting_ || closeWhenSaved_) return;
  QWidget* owner = isVisible() && !isMinimized() ? this : nullptr;
  if (clipboardPage) owner = historyDialog_;
  AppSettingsDialog dialog(settings_, trayAvailable(), owner);
  if (clipboardPage) dialog.showClipboardSettings();
  if (dialog.exec() != QDialog::Accepted) return;
  updateTray();
  if (!dialog.restartRequested() && historyDialog_ && historyDialog_->isVisible() &&
      historyDialog_->isQuickPopup() != settings_->values().clipboardPopup)
    showClipboardHistory();
  if (!dialog.restartRequested()) return;
  restartRequested_ = true;
  quitting_ = true;  // Bypass close-to-tray and save the current playback position.
  close();
}

void MainWindow::restoreSettings() {
  restoringSettings_ = true;
  QSettings settings;
  const auto session = PlayerSession::load(settings, *playlistModel_, *imageModel_);
  requestVideoDurations({}, 0, playlistModel_->rowCount() - 1);
  playMode_ = session.order;
  playlistPanel_->setPlayMode(static_cast<int>(playMode_));
  activateList(session.imagesActive);
  showEmptyMediaState();
  playlistPanel_->setVisible(session.playlistVisible);
  playlistSeparator_->setVisible(session.playlistVisible);
  if (playlistPanel_->isVisible()) playlistPanel_->refreshThumbnails();
  updatePlaylistPanelMinimumWidth();
  volumeSlider_->setValue(session.volume);
  engine_.setPlaybackRate(session.rate);
  updatePlaybackRateControls();
  applyPlaybackSettings();
  playback_.setPositions(session.positions);
  restoringSettings_ = false;
  syncControlAvailability();
  QTimer::singleShot(0, this, &MainWindow::layoutControls);
  // Restore the last visible media without starting playback automatically.
  // Wait until the main window and stacked image viewport have their final
  // size; fitting before this point computes from a near-zero viewport.
  QTimer::singleShot(50, this, [this, restoreImage = session.currentIsImage] {
    if (playlistPanel_->isVisible()) playlistPanel_->refreshThumbnails();
    if (!startupSelectionPending_) return;
    startupSelectionPending_ = false;
    if (restoreImage && imageModel_->currentIndex() >= 0) {
      showImageIndex(imageModel_->currentIndex());
      return;
    }
    if (!restoreImage && playlistModel_->currentIndex() >= 0) {
      // Startup should restore a still preview, not create a libVLC player
      // that has to start decoding before it can be paused. The FFmpeg path
      // displays the selected video's first frame without any playback.
      previewVideoIndex(playlistModel_->currentIndex());
    }
  });
}

void MainWindow::saveSettings() {
  if (previewOwner_) return;
  QSettings settings;
  PlayerSession session;
  session.order = playMode_;
  session.imagesActive = showingImageList_;
  session.currentIsImage = showingImage_;
  session.playlistVisible = playlistPanel_->isVisible();
  session.volume = volumeSlider_->value();
  session.rate = engine_.playbackRate();
  session.positions = playback_.positions();
  session.save(settings, *playlistModel_, *imageModel_);
}

void MainWindow::scheduleSaveSettings() {
  if (previewOwner_) return;
  if (!settingsSaveTimer_) {
    saveSettings();
    return;
  }
  settingsSaveTimer_->start();
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (previewOwner_) {
    playback_.close();
    CommonWindow::closeEvent(event);
    return;
  }
#ifndef QT_NO_SESSIONMANAGER
  if (qApp->isSavingSession()) quitting_ = true;
#endif
  if (!quitting_ && !closeWhenSaved_ && settings_->values().closeToTray && trayAvailable()) {
    restoreWindowAfterRecording_ = false;
    hide();
    event->ignore();
    return;
  }
  if (screenRecorder_.isActive()) {
    closeWhenSaved_ = true;
    stopScreenRecording();
    event->ignore();
    return;
  }
  quitting_ = true;
  if (historyDialog_) historyDialog_->hide();
#ifdef ASTER_FILE_SEARCH
  if (fileSearch_) fileSearch_->hide();
#endif
  if (tray_) tray_->hide();
  capture_.cancelSelection();
  library_->stopScanning();
  saveSettings();
  playback_.close();
  CommonWindow::closeEvent(event);
  if (event->isAccepted()) {
    for (auto* preview : previews_) preview->close();
    emit exitRequested();
  }
}
