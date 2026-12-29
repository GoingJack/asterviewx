#include "MainWindow.h"

#include "AppMenu.h"
#include "AppSettings.h"
#include "ScreenSelectionOverlay.h"

#include <QAction>
#include <QApplication>
#include <QPainter>
#include <QSystemTrayIcon>
#include <QTimer>

namespace {
using State = ScreenRecorderService::State;

QIcon trayMenuGlyph(const QString& name) {
  QIcon icon(":/player-icons/" + name + ".svg");
#ifdef Q_OS_MACOS
  // AppKit tints template images for light, dark and highlighted menu rows.
  // The app mark and red record dot retain their own colors.
  icon.setIsMask(true);
#endif
  return icon;
}

QIcon trayIcon(State state) {
#ifdef Q_OS_MACOS
  QIcon icon(":/player-icons/tray-template.png");
  icon.setIsMask(true);
  return icon;
#else
  QPixmap tile(":/player-icons/app-mark.png");
  if (state != State::Stopped) {
    QPainter painter(&tile);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#ffffff"), 12));
    painter.setBrush(state == State::Paused ? QColor("#ffb236") : QColor("#ef3946"));
    painter.drawEllipse(QPoint(197, 197), 50, 50);
  }
  return QIcon(tile);
#endif
}
}  // namespace

bool MainWindow::trayAvailable() const {
  return tray_ && tray_->isVisible() && QSystemTrayIcon::isSystemTrayAvailable();
}

QString MainWindow::recordingActionText() const {
  const QString title = screenRecorder_.isActive() ? tr("Stop screen recording") : tr("Record screen…");
  return title + '\t' + settings_->values().recording.toString(QKeySequence::NativeText);
}

void MainWindow::enableSystemTray() {
  if (tray_) return;
  tray_ = new QSystemTrayIcon(this);
  auto* menu = new AppMenu(this);
  menu->setObjectName("trayMenu");
  menu->addAction(QIcon(":/player-icons/app-mark.png"), tr("Show player"), this,
                  &MainWindow::showPlayer);
  menu->addSeparator();
  trayScreenshot_ = menu->addAction(trayMenuGlyph("capture"), tr("Screenshot"),
                                    this, &MainWindow::takeScreenShot);
  trayRecording_ = menu->addAction(tr("Record screen…"), this, &MainWindow::recordScreenArea);
  trayPause_ = menu->addAction(tr("Pause recording"), this, [this] {
    screenRecorder_.setPaused(screenRecorder_.state() == State::Recording);
  });
  trayClipboard_ = menu->addAction(trayMenuGlyph("clipboard"), clipboardActionText(),
                                   this, &MainWindow::showClipboardHistory);
  trayClipboard_->setObjectName("trayClipboard");
#ifdef ASTER_FILE_SEARCH
  auto* fileSearch = menu->addAction(trayMenuGlyph("search"), tr("File search"),
                                     this, &MainWindow::showFileSearch);
  fileSearch->setObjectName("trayFileSearch");
  connect(menu, &QMenu::aboutToShow, this, [this, fileSearch] {
    fileSearch->setEnabled(!QApplication::activeModalWidget() && !quitting_ &&
                           !closeWhenSaved_ && !screenshotStarting_ && !screenSelectionOverlay_);
  });
#endif
  menu->addSeparator();
  traySettings_ = menu->addAction(trayMenuGlyph("record-settings"),
                                  tr("Application settings…"), this, &MainWindow::openAppSettings);
  trayQuit_ = menu->addAction(trayMenuGlyph("close"), tr("Quit AsterViewX"), this, [this] {
    quitting_ = true;
    close();
  });
  for (auto* action : menu->actions()) action->setMenuRole(QAction::NoRole);
  connect(menu, &QMenu::aboutToShow, this, &MainWindow::updateTray);
  tray_->setContextMenu(menu);
  connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
#ifdef Q_OS_MACOS
    // Clicking the status item opens its menu.
    if (reason == QSystemTrayIcon::DoubleClick) showPlayer();
#else
    if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) showPlayer();
#endif
  });
  connect(tray_, &QSystemTrayIcon::messageClicked, this, &MainWindow::showPlayer);
  connect(&screenRecorder_, &ScreenRecorderService::recordingStarted, this, &MainWindow::updateTray);
  connect(&screenRecorder_, &ScreenRecorderService::recordingPaused, this, &MainWindow::updateTray);
  connect(&screenRecorder_, &ScreenRecorderService::recordingFinished, this, &MainWindow::updateTray);
  connect(&screenRecorder_, &ScreenRecorderService::recordingCancelled, this, &MainWindow::updateTray);
  connect(&screenRecorder_, &ScreenRecorderService::recordingFailed, this, &MainWindow::updateTray);
  updateTray();
  tray_->show();
}

void MainWindow::updateTray() {
  if (!tray_) return;
  const State state = screenRecorder_.state();
  const bool paused = state == State::Paused;
  const bool active = state != State::Stopped;
  const bool dialog = QApplication::activeModalWidget() != nullptr;
  const bool ready = !dialog && !quitting_ && !closeWhenSaved_;
  const bool idle = ready && !screenshotStarting_ && !screenSelectionOverlay_ && !active;
  tray_->setIcon(trayIcon(state));
  tray_->setToolTip(paused ? tr("AsterViewX · Recording paused")
                           : active ? tr("AsterViewX · Recording") : QStringLiteral("AsterViewX"));
  trayScreenshot_->setText(tr("Take screenshot\t%1").arg(
      settings_->values().screenshot.toString(QKeySequence::NativeText)));
  trayScreenshot_->setEnabled(idle);
  trayClipboard_->setText(clipboardActionText());
  trayClipboard_->setEnabled(idle);
  trayRecording_->setText(state == State::Stopping ? tr("Saving recording…") : recordingActionText());
  trayRecording_->setIcon(active ? trayMenuGlyph("stop") : QIcon(":/player-icons/record.svg"));
  trayRecording_->setEnabled(idle || (ready && active && state != State::Stopping));
  trayPause_->setVisible(paused || state == State::Recording);
  trayPause_->setEnabled(ready);
  trayPause_->setIcon(trayMenuGlyph(paused ? "play" : "pause"));
  trayPause_->setText(paused ? tr("Resume recording") : tr("Pause recording"));
  traySettings_->setEnabled(idle);
  trayQuit_->setEnabled(ready);
  trayQuit_->setText(active ? tr("Save recording and quit") : tr("Quit AsterViewX"));
}

void MainWindow::handleLaunchRequest(const QStringList& files) {
  if (quitting_ || closeWhenSaved_) return;
  // Don't expose the player while the desktop is being captured or a
  // selection is in progress. Deliver the request when selection finishes.
  const auto retry = [this, files] { handleLaunchRequest(files); };
  if (screenshotStarting_) {
    QTimer::singleShot(250, this, retry);
    return;
  }
  if (screenSelectionOverlay_ && !screenRecorder_.isActive()) {
    connect(screenSelectionOverlay_, &QObject::destroyed, this, retry, Qt::QueuedConnection);
    return;
  }
  showPlayer();
  if (!files.isEmpty()) openMediaFiles(files);
}

void MainWindow::showPlayer() {
  if (auto* dialog = QApplication::activeModalWidget()) {
    dialog->raise();
    dialog->activateWindow();
    return;
  }
  if (quitting_ || screenshotStarting_ || (screenSelectionOverlay_ && !screenRecorder_.isActive()))
    return;
  setWindowState(windowState() & ~Qt::WindowMinimized);
  show();
  raise();
  activateWindow();
}
