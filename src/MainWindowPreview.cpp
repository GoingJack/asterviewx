#include "MainWindow.h"

#include "ImageViewerWindow.h"
#include "PlaylistModel.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QScreen>
#include <QShortcut>
#include <QSlider>
#include <QTimer>
#include <QToolTip>

#include <algorithm>

MainWindow::~MainWindow() {
  // Top-level previews have no native owner, so minimizing the library never
  // hides them. Release them before QApplication (also on session shutdown).
  qApp->removeEventFilter(this);
  const auto windows = previews_;
  for (auto* window : windows) delete window;
}

QAction* MainWindow::createPreviewAction(QWidget* window) {
  auto* action = new QAction(QIcon(":/player-icons/new-window.svg"), tr("Open in new window"), window);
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
  rendererCombo_->setCurrentIndex(source.rendererCombo_->currentIndex());
  showFps_ = source.showFps_;
  showVideoInfo_ = source.showVideoInfo_;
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

void MainWindow::openOcrPreview(const QImage& image, const QString& title, QWidget* source) {
  if (image.isNull()) return;
  auto* owner = previewOwner_ ? previewOwner_ : this;
  auto* window = new CommonWindow;
  window->setMinimumSize(560, 360);
  auto* viewer = owner->createImagePreview(window, nullptr, title);
  owner->showPreviewWindow(window, source ? source : this);
  viewer->showSnapshot(image, title);
}

void MainWindow::pasteImageForOcr() {
  auto* source = QApplication::activeWindow();
  const QImage image = QApplication::clipboard()->image();
  if (image.isNull()) {
    const auto message = tr("No image on the clipboard");
    if (source && source != this)
      QToolTip::showText(source->frameGeometry().center(), message, source);
    else showRecordNotice(message);
    return;
  }
  openOcrPreview(image, tr("Clipboard image"), source);
}

ImageViewerWindow* MainWindow::createImagePreview(CommonWindow* window, QAction* action,
                                                  const QString& title) {
  auto* viewer = new ImageViewerWindow(window, action, ImageViewerWindow::Mode::Standalone);
  viewer->bindOcrSettings(settings_);
  window->setWindowContent(viewer);
  window->setWindowTitle(tr("%1 — AsterViewX Preview").arg(title));
  connect(viewer, &ImageViewerWindow::pasteImageRequested, this, &MainWindow::pasteImageForOcr);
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
  window->show();
  window->raise();
  window->activateWindow();
}
