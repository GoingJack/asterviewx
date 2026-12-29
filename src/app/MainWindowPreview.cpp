#include "MainWindow.h"

#include "app/settings/AppSettings.h"
#include "clipboard/ClipboardDialog.h"
#include "clipboard/ClipboardHistory.h"
#include "media/library/PlaylistModel.h"
#include "media/viewer/ImageViewerWindow.h"
#include "ui/AppIcons.h"
#include "ui/feedback/AppToolTip.h"
#ifdef ASTER_FILE_SEARCH
#include "filesearch/FileSearchDialog.h"
#endif

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QMessageBox>
#include <QScreen>
#include <QShortcut>
#include <QSlider>
#include <QTimer>

#include <algorithm>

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

QAction* MainWindow::createPreviewAction(QWidget* window) {
  auto* action = new QAction(AppIcons::get("new-window"), tr("Open in new window"), window);
  action->setObjectName("openInNewWindow");
  action->setShortcut(QKeySequence::New);
  action->setAutoRepeat(false);
  action->setToolTip(action->text() + " (" + action->shortcut().toString(QKeySequence::NativeText) + ")");
  window->addAction(action);
  return action;
}

void MainWindow::setVideoTitle(const QString& file) {
  const auto title = previewOwner_ ? tr("%1 — AsterViewX Preview") : tr("%1 — AsterViewX");
  setWindowTitle(title.arg(QFileInfo(file).fileName()));
}

MainWindow::MainWindow(MainWindow& owner, const MainWindow& source, const QString& video)
    : previewOwner_(&owner) {
  setMinimumSize(560, 360);
  buildUi();
  connectSignals();
  qApp->installEventFilter(this);
  startupSelectionPending_ = false;
  volumeSlider_->setValue(source.volumeSlider_->value());
  engine_.setPlaybackRate(source.engine_.playbackRate());
  updatePlaybackRateControls();
  applyPlaybackSettings();
  connect(owner.settings_, &AppSettings::preferencesSaved, this, &MainWindow::applyPlaybackSettings);
  if (source.subtitles_.contains(video)) subtitles_.insert(video, source.subtitles_.value(video));

  // Start on the displayed frame, even if the source player is running.
  // Do not start a second audio stream until Play is explicitly requested.
  const bool current = source.selectedVideoFile() == video && source.positionSlider_->maximum() > 0;
  resumePositions_[video] = current ? source.positionSlider_->value()
                                    : source.resumePositions_.value(video);
  const auto duration = source.playlistModel_->durationAt(source.playlistModel_->indexOf(video));
  if (source.videoInfoCache_.contains(video))
    videoInfoCache_.insert(video, source.videoInfoCache_.value(video));
  playlistModel_->setItems({{video, duration}});
  requestVideoDurations({}, 0, 0);
  previewVideoIndex(0);
}

void MainWindow::openIndependentPreview(const QString& file) {
  if (!QFileInfo(file).isFile()) {
    showRecordNotice(tr("File unavailable: %1").arg(QFileInfo(file).fileName()));
    return;
  }
  auto* owner = previewOwner_ ? previewOwner_ : this;
  if (PlaylistModel::isSupportedImage(file)) {
    owner->openImagePreview(file, this);
  } else if (PlaylistModel::isSupportedVideo(file)) {
    owner->showPreviewWindow(new MainWindow(*owner, *this, file), this);
  }
}

void MainWindow::openImagePreview(const QString& file, QWidget* source, bool extractText) {
  // An image needs only the existing image tools, no decoder threads, video
  // surface, library scan or hotkey registration.
  auto* window = new CommonWindow;
  window->setMinimumSize(560, 360);
  auto* action = createPreviewAction(window);
  connect(action, &QAction::triggered, window, [this, window, file] {
    openImagePreview(file, window);
  });
  auto* viewer = createImagePreview(window, action, QFileInfo(file).fileName());
  showPreviewWindow(window, source);
  viewer->showImage(file, 0, 1);
  if (extractText) viewer->extractText();
}

void MainWindow::openSnapshot(const QImage& image, const QString& title, QWidget* source,
                              bool withOcr) {
  if (image.isNull()) return;
  auto* owner = previewOwner_ ? previewOwner_ : this;
  auto* window = new CommonWindow;
  window->setMinimumSize(560, 360);
  auto* viewer = owner->createImagePreview(window, nullptr, title);
  owner->showPreviewWindow(window, source ? source : this);
  viewer->showSnapshot(image, title, withOcr);
}

void MainWindow::pasteImageForOcr() {
  auto* source = QApplication::activeWindow();
  const QImage image = QApplication::clipboard()->image();
  if (image.isNull()) {
    const auto message = tr("No image on the clipboard");
    if (source && source != this)
      AppToolTip::showText(source, message, AppToolTip::Placement::Center);
    else showRecordNotice(message);
    return;
  }
  openSnapshot(image, tr("Clipboard image"), source);
}

QString MainWindow::clipboardActionText() const {
  return tr("Clipboard history\t%1").arg(
      settings_->values().clipboardKey.toString(QKeySequence::NativeText));
}

void MainWindow::showClipboardHistory() { presentClipboard(false); }

void MainWindow::presentClipboard(bool fromShortcut) {
  if (QApplication::activeModalWidget() || quitting_ || closeWhenSaved_ || screenshotStarting_ ||
      screenSelectionOverlay_ || screenRecorder_.isActive()) return;
  const bool popup = settings_->values().clipboardPopup;
  if (historyDialog_ && historyDialog_->isQuickPopup() != popup) {
    historyDialog_->hide();
    historyDialog_->deleteLater();
    historyDialog_ = nullptr;
  }
  if (!historyDialog_) {
    // A parentless dialog can open from the tray without restoring the player.
    historyDialog_ = new ClipboardDialog(history_, popup);
    connect(historyDialog_, &ClipboardDialog::settingsRequested, this, [this] { showSettings(true); });
    connect(historyDialog_, &ClipboardDialog::enableRequested, this, [this] {
      auto values = settings_->values();
      values.clipboard.enabled = true;
      const auto error = settings_->save(values);
      if (!error.isEmpty()) QMessageBox::warning(historyDialog_, tr("Clipboard history"), error);
    });
    connect(historyDialog_, &ClipboardDialog::previewRequested, this,
            [this](const QImage& image, bool ocr) {
      openSnapshot(image, tr("Clipboard image"), historyDialog_, ocr);
    });
    connect(historyDialog_, &ClipboardDialog::pinImageRequested, this, [this](const QImage& image) {
      auto* screen = QGuiApplication::screenAt(historyDialog_->frameGeometry().center());
      if (!screen) screen = QGuiApplication::primaryScreen();
      const auto area = screen->availableGeometry();
      QSize size = image.size() / image.devicePixelRatio();
      if (size.width() > area.width() || size.height() > area.height())
        size.scale(area.size() * .8, Qt::KeepAspectRatio);
      QRect rect(QPoint(), size);
      rect.moveCenter(area.center());
      pinImage(image, rect);
    });
    connect(historyDialog_, &ClipboardDialog::pasteFailed, this, [this] {
      showRecordNotice(tr("Direct paste unavailable. Paste manually from the clipboard."));
    });
  }
  if (fromShortcut && historyDialog_->isActiveWindow() && historyDialog_->isVisible()) {
    historyDialog_->reject();
    return;
  }
  const bool allowPaste = fromShortcut && history_->options().directPaste;
  historyDialog_->present(allowPaste ? ClipboardPlatform::previousWindow() : nullptr);
}

ImageViewerWindow* MainWindow::createImagePreview(CommonWindow* window, QAction* action,
                                                  const QString& title) {
  auto* viewer = new ImageViewerWindow(window, action, ImageViewerWindow::Mode::Standalone);
  viewer->bindOcrSettings(settings_);
  window->setWindowContent(viewer);
  window->setWindowTitle(tr("%1 — AsterViewX Preview").arg(title));
  connect(viewer, &ImageViewerWindow::pasteImageRequested, this, &MainWindow::pasteImageForOcr);
  connect(viewer, &ImageViewerWindow::historyRequested, this, &MainWindow::showClipboardHistory);
  connect(new QShortcut(QKeySequence::Paste, window), &QShortcut::activated,
          this, &MainWindow::pasteImageForOcr);
  connect(new QShortcut(QKeySequence(Qt::Key_Escape), window), &QShortcut::activated,
          window, [window, viewer] { if (!viewer->dismissOcr()) window->close(); });
  QTimer::singleShot(0, viewer, &ImageViewerWindow::fitImage);
  return viewer;
}

void MainWindow::showPreviewWindow(CommonWindow* window, QWidget* source) {
  window->setAttribute(Qt::WA_DeleteOnClose);
  window->setObjectName("mediaPreview");
  connect(new QShortcut(QKeySequence::Close, window), &QShortcut::activated, window, &QWidget::close);
  connect(window, &QObject::destroyed, this, [this, window] { previews_.remove(window); });
  auto* screen = QGuiApplication::screenAt(source->frameGeometry().center());
  if (!screen) screen = QGuiApplication::primaryScreen();
  const auto area = screen->availableGeometry().adjusted(12, 12, -12, -12);
  const QSize size = QSize(900, 560).boundedTo(area.size()).expandedTo(window->minimumSize());
  // Cascade towards the side with more room, wrapping positions on small
  // displays without restricting the number of windows.
  const auto cascade = [this](int origin, int first, int last) {
    if (first >= last) return first;
    origin = std::clamp(origin, first, last);
    const int direction = last - origin >= origin - first ? 1 : -1;
    const int room = std::max(last - origin, origin - first);
    const int steps = std::max(1, room / 28);
    return origin + direction * std::min(room, 28 * (1 + int(previews_.size() % steps)));
  };
  const QPoint position(cascade(source->x(), area.left(), area.right() - size.width() + 1),
                        cascade(source->y(), area.top(), area.bottom() - size.height() + 1));
  previews_.insert(window);
  window->resize(size);
  window->move(position);
  window->showAndActivate();
}
