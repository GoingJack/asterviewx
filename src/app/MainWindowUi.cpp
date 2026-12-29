#include "MainWindow.h"

#include "base/Format.h"
#include "media/VideoMetadataLoader.h"
#include "media/VideoPreviewLoader.h"
#include "media/library/LibraryController.h"
#include "media/library/PlaylistModel.h"
#include "media/library/PlaylistPanel.h"
#include "media/player/VideoStill.h"
#include "media/player/YuvOpenGLWidget.h"
#include "media/viewer/ImageViewerWindow.h"
#include "ui/AppIcons.h"
#include "ui/controls/AppControls.h"
#include "ui/menu/AppMenu.h"
#ifdef ASTER_SPEECH
#include "speech/SpeechDialog.h"
#endif

#include <QAction>
#include <QActionGroup>
#include <QCursor>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {
// Keep the track stationary even when the system font uses proportional digits.
class PlaybackTimeLabel final : public QLabel {
 public:
  using QLabel::QLabel;

  QSize sizeHint() const override {
    const int height = QLabel::sizeHint().height();
    const QFontMetricsF metrics(font());
    qreal digitWidth = 0;
    for (char c = '0'; c <= '9'; ++c)
      digitWidth = std::max(digitWidth, metrics.horizontalAdvance(QLatin1Char(c)));
    const auto margins = contentsMargins();
    qreal width = margins.left() + margins.right();
    digitWidth = std::ceil(digitWidth);
    for (const QChar c : text())
      width += c.isDigit() ? digitWidth : metrics.horizontalAdvance(c);
    return {static_cast<int>(std::ceil(width)), height};
  }

  QSize minimumSizeHint() const override { return sizeHint(); }
};
}  // namespace

void MainWindow::buildWelcomePage() {
  emptyMediaWidget_->setObjectName("welcome");
  emptyMediaWidget_->setAttribute(Qt::WA_StyledBackground);
  auto* welcome = new QVBoxLayout(emptyMediaWidget_);
  welcome->setSpacing(0);
  welcome->addStretch();
  auto* mark = new QLabel(emptyMediaWidget_);
  mark->setPixmap(QIcon(":/player-icons/app-mark.png").pixmap(84, 84));
  welcome->addWidget(mark, 0, Qt::AlignHCenter);
  welcome->addSpacing(16);
  auto* brand = new QLabel(tr("AsterViewX"), emptyMediaWidget_);
  brand->setObjectName("brand");
  welcome->addWidget(brand, 0, Qt::AlignHCenter);
  welcome->addSpacing(6);
  welcome->addWidget(new QLabel(tr("Drop videos, images or folders here"), emptyMediaWidget_),
                     0, Qt::AlignHCenter);
  welcome->addSpacing(30);
  auto* actions = new QHBoxLayout;
  actions->setSpacing(12);
  actions->addStretch();
  const auto addActionButton = [&](const QString& text, const QString& icon,
                                   void (MainWindow::*handler)()) {
    auto* button = new QPushButton(AppIcons::get(icon), text, emptyMediaWidget_);
    button->setCursor(Qt::PointingHandCursor);
    button->setIconSize(QSize(22, 22));
    connect(button, &QPushButton::clicked, this, handler);
    actions->addWidget(button);
    return button;
  };
  auto* open = addActionButton(tr("Open files"), "folder", &MainWindow::openFiles);
  open->setObjectName("openMedia");
  open->setToolTip(QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText));
  homeRecordButton_ = addActionButton(tr("Record screen"), "record", &MainWindow::recordScreenArea);
  addActionButton(tr("Screenshot"), "capture", &MainWindow::takeScreenShot);
  auto* library = addActionButton(tr("Library"), "playlist", &MainWindow::togglePlaylistPanel);
  library->setToolTip(tr("Search library (%1)").arg(
      QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText)));
  actions->addStretch();
  welcome->addLayout(actions);
#if defined(ASTER_SPEECH) || defined(ASTER_FILE_SEARCH)
  welcome->addSpacing(12);
  auto* utilities = new QHBoxLayout;
  utilities->setSpacing(10);
  utilities->addStretch();
#ifdef ASTER_FILE_SEARCH
  auto* find = new QPushButton(fileSearchAction_->icon(), fileSearchAction_->text(), emptyMediaWidget_);
  find->setObjectName("welcomeFileSearch");
  find->setCursor(Qt::PointingHandCursor);
  connect(fileSearchAction_, &QAction::changed, find, [this, find] {
    find->setToolTip(fileSearchAction_->shortcut().toString(QKeySequence::NativeText));
  });
  connect(find, &QPushButton::clicked, fileSearchAction_, &QAction::trigger);
  utilities->addWidget(find);
#endif
#ifdef ASTER_SPEECH
  auto* speech = new QPushButton(transcribeAction_->icon(), transcribeAction_->text(), emptyMediaWidget_);
  speech->setObjectName("welcomeSpeech");
  speech->setCursor(Qt::PointingHandCursor);
  speech->setToolTip(transcribeAction_->shortcut().toString(QKeySequence::NativeText));
  connect(speech, &QPushButton::clicked, transcribeAction_, &QAction::trigger);
  utilities->addWidget(speech);
#endif
  utilities->addStretch();
  welcome->addLayout(utilities);
#endif
  welcome->addSpacing(24);
  welcome->addStretch();
  emptyMediaWidget_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(emptyMediaWidget_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
}

void MainWindow::buildUi() {
#ifdef ASTER_FILE_SEARCH
  if (!previewOwner_) {
    fileSearchAction_ = new QAction(AppIcons::get("search"), tr("File search"), this);
    fileSearchAction_->setObjectName("openFileSearch");
    fileSearchAction_->setAutoRepeat(false);
    addAction(fileSearchAction_);
    connect(fileSearchAction_, &QAction::triggered, this, &MainWindow::showFileSearch);
  }
#endif
  auto* root = new QWidget(this);
  auto* rootLayout = new QHBoxLayout(root);
  rootLayout->setContentsMargins(0, 0, 0, 0);
  rootLayout->setSpacing(0);

  videoStack_ = new QStackedWidget(root);
  videoStack_->setObjectName("videoStack");
  videoStack_->setStyleSheet("#videoStack { background: black; }");
  videoStack_->setContextMenuPolicy(Qt::CustomContextMenu);
  videoStack_->setMouseTracking(true);
  videoStack_->setFocusPolicy(Qt::ClickFocus);

  yuvWidget_ = new YuvOpenGLWidget(videoStack_);
  yuvWidget_->setContextMenuPolicy(Qt::CustomContextMenu);
  yuvWidget_->setMouseTracking(true);
  videoPreviewWidget_ = new VideoStill(videoStack_);
  videoPreviewWidget_->setContextMenuPolicy(Qt::CustomContextMenu);
  videoPreviewWidget_->setMouseTracking(true);
  nativeWidget_ = new QWidget(videoStack_);
  nativeWidget_->setStyleSheet("background: black;");
  nativeWidget_->setContextMenuPolicy(Qt::CustomContextMenu);
  nativeWidget_->setMouseTracking(true);
  // An explicit empty page prevents either renderer from retaining its last
  // frame when a list is selected but has no current item.
  emptyMediaWidget_ = new QWidget(videoStack_);
#ifdef ASTER_SPEECH
  transcribeAction_ = new QAction(AppIcons::get("transcribe"), SpeechDialog::actionText(), this);
  transcribeAction_->setObjectName("transcribeMedia");
  transcribeAction_->setShortcut(QKeySequence("Ctrl+Shift+T"));
  transcribeAction_->setAutoRepeat(false);
  addAction(transcribeAction_);
  connect(transcribeAction_, &QAction::triggered, this, [this] { openTranscription(selectedVideoFile()); });
#endif
  if (!previewOwner_) buildWelcomePage();
  openPreviewAction_ = createPreviewAction(this);
  connect(openPreviewAction_, &QAction::triggered, this, [this] {
    openIndependentPreview(showingImage_ ? imageViewer_->currentFile() : selectedVideoFile());
  });
  timelinePreviewLoader_ = new VideoPreviewLoader(this);
  videoMetadataLoader_ = new VideoMetadataLoader(this);
  videoStack_->addWidget(yuvWidget_);
  videoStack_->addWidget(videoPreviewWidget_);
  videoStack_->addWidget(nativeWidget_);
  videoStack_->addWidget(emptyMediaWidget_);
  if (!previewOwner_) {
    imageViewer_ = new ImageViewerWindow(videoStack_, openPreviewAction_);
    videoStack_->addWidget(imageViewer_);
  }

  // The controls float above the video, so fading them never resizes the frame.
  controls_ = new QWidget(videoStack_);
  controls_->setObjectName("controls");
  controls_->setAttribute(Qt::WA_StyledBackground);
  controls_->setContextMenuPolicy(Qt::CustomContextMenu);
  auto* controlsLayout = new QHBoxLayout(controls_);
  controlsLayout->setContentsMargins(12, 4, 12, 4);
  controlsLayout->setSpacing(6);
  const auto controlButton = [this](const QString& icon, const QString& text) {
    auto* button = AppControls::iconButton(controls_, icon, text, 20);
    button->setFixedSize(32, 32);
    button->setFocusPolicy(Qt::TabFocus);
    button->setCursor(Qt::PointingHandCursor);
    return button;
  };
  playButton_ = controlButton("play", tr("Play"));
  playButton_->setObjectName("playToggle");
  muteButton_ = controlButton("volume", tr("Mute"));
  muteButton_->setObjectName("volumeToggle");

  playbackRateMenu_ = new AppMenu(this);
  playbackRateMenu_->setObjectName("rateMenu");
  auto* rates = new QActionGroup(playbackRateMenu_);
  for (float rate : {0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f}) {
    auto* action = playbackRateMenu_->addAction(tr("%1×").arg(rate));
    action->setData(rate);
    action->setCheckable(true);
    rates->addAction(action);
  }

  positionSlider_ = new AppSlider(Qt::Horizontal, controls_);
  positionSlider_->setRange(0, 1000);
  positionSlider_->setMinimumWidth(76);
  positionSlider_->setAccessibleName(tr("Playback position"));
  positionSlider_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  positionSlider_->setMouseTracking(true);
  positionSlider_->setCursor(Qt::PointingHandCursor);
  timeLabel_ = new PlaybackTimeLabel("00:00 / 00:00", controls_);
  timeLabel_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
  timeLabel_->setContentsMargins(0, 0, 12, 0);
  controlsLayout->addWidget(playButton_);
  controlsLayout->addWidget(timeLabel_);
  controlsLayout->addWidget(positionSlider_, 1);
  controlsLayout->addWidget(muteButton_);

  // A sibling of the bar can extend above it without clipping or resizing the video.
  volumeSlider_ = new AppSlider(Qt::Vertical, videoStack_);
  volumeSlider_->setObjectName("volumePopup");
  volumeSlider_->setRange(0, 100);
  volumeSlider_->setValue(90);
  volumeSlider_->setAccessibleName(tr("Volume"));
  volumeSlider_->setFixedSize(30, 124);
  volumeSlider_->setCursor(Qt::PointingHandCursor);
  volumeSlider_->setFocusPolicy(Qt::NoFocus);
  volumeSlider_->hide();
  volumeHideTimer_ = new QTimer(this);
  volumeHideTimer_->setSingleShot(true);
  connect(volumeHideTimer_, &QTimer::timeout, this, [this] {
    if (!volumeSlider_->isSliderDown()) volumeSlider_->hide();
  });

  rootLayout->addWidget(videoStack_, 1);
  playlistModel_ = new PlaylistModel(this);
  if (!previewOwner_) {
    imageModel_ = new PlaylistModel(this);
    library_ = new LibraryController(*playlistModel_, *imageModel_, this);
    playlistSeparator_ = new QFrame(root);
    playlistSeparator_->setObjectName(QStringLiteral("playlistSeparator"));
    playlistSeparator_->setFixedWidth(1);
    playlistSeparator_->hide();
    rootLayout->addWidget(playlistSeparator_);
    playlistPanel_ = new PlaylistPanel(playlistModel_, root);
    playlistPanel_->setScreenshotDirectory(CaptureController::screenshotDirectory());
    playlistPanel_->setRecordingDirectory(CaptureController::recordingDirectory());
    playlistPanel_->setCaptureDirectories(CaptureController::recordingLocations());
    playlistPanel_->setImageListActive(false);
    playlistPanel_->hide();
    rootLayout->addWidget(playlistPanel_);
  }
  setWindowContent(root);

  recordNotice_ = new QLabel(videoStack_);
  recordNotice_->setTextFormat(Qt::PlainText);
  recordNotice_->setMaximumWidth(560);
  recordNotice_->setWordWrap(true);
  recordNotice_->setObjectName("playerNotice");
  recordNotice_->hide();
  volumeNotice_ = new QLabel(videoStack_);
  volumeNotice_->setAttribute(Qt::WA_TransparentForMouseEvents);
  volumeNotice_->setObjectName("playerNotice");
  volumeNotice_->hide();
  fpsLabel_ = new QLabel(QStringLiteral("FPS --"), videoStack_);
  fpsLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  fpsLabel_->setObjectName("fpsCounter");
  fpsLabel_->adjustSize();
  fpsLabel_->move(16, 16);
  fpsLabel_->hide();
  videoInfoLabel_ = new QLabel(videoStack_);
  videoInfoLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  videoInfoLabel_->setTextInteractionFlags(Qt::NoTextInteraction);
  videoInfoLabel_->setWordWrap(true);
  videoInfoLabel_->setTextFormat(Qt::PlainText);
  videoInfoLabel_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  videoInfoLabel_->setObjectName("videoInfo");
  videoInfoLabel_->hide();
  recordNoticeTimer_ = new QTimer(this);
  recordNoticeTimer_->setSingleShot(true);
  recordNoticeTimer_->setInterval(5000);
  connect(recordNoticeTimer_, &QTimer::timeout, this, [this] {
    recordNotice_->hide();
    layoutNotices();
  });
  volumeNoticeTimer_ = new QTimer(this);
  volumeNoticeTimer_->setSingleShot(true);
  volumeNoticeTimer_->setInterval(1200);
  connect(volumeNoticeTimer_, &QTimer::timeout, this, [this] {
    volumeNotice_->hide();
    layoutNotices();
  });
  timelinePreview_ = new QWidget(videoStack_);
  timelinePreview_->setAttribute(Qt::WA_TransparentForMouseEvents);
  timelinePreview_->setObjectName("timelinePreview");
  timelinePreview_->setAttribute(Qt::WA_StyledBackground);
  timelinePreviewImage_ = new QLabel(timelinePreview_);
  timelinePreviewImage_->setAlignment(Qt::AlignCenter);
  timelinePreviewImage_->resize(198, 112);
  timelinePreviewTime_ = new QLabel(QStringLiteral("00:00"), timelinePreview_);
  timelinePreviewTime_->setObjectName("previewTime");
  timelinePreviewTime_->setAlignment(Qt::AlignCenter);
  timelinePreview_->hide();
  timelinePreviewTimer_ = new QTimer(this);
  timelinePreviewTimer_->setSingleShot(true);
  timelinePreviewTimer_->setInterval(100);
  connect(timelinePreviewTimer_, &QTimer::timeout, this, [this] {
    const int index = playlistModel_->currentIndex();
    if (!timelinePreview_->isVisible() || showingImageList_ || index < 0) return;
    const QString file = playlistModel_->fileAt(index);
    timelinePreviewPath_ = file;
    timelinePreviewLoader_->request(
        file, pendingTimelinePreviewTimeMs_, ++timelinePreviewRequestId_, QSize(198, 112));
  });
  collapsedMinimumWidth_ = minimumWidth();
  // A wide sidebar size hint (e.g. translated tabs) must not shrink the
  // video below the space reserved for the transport controls.
  videoStack_->setMinimumWidth(collapsedMinimumWidth_);

  controlsHideTimer_ = new QTimer(this);
  controlsHideTimer_->setInterval(100);
  controlsOpacity_ = new QGraphicsOpacityEffect(controls_);
  controlsOpacity_->setOpacity(1.0);
  controls_->setGraphicsEffect(controlsOpacity_);
  controlsAnimation_ = new QPropertyAnimation(controlsOpacity_, "opacity", this);
  controlsAnimation_->setDuration(180);
  controlsAnimation_->setEasingCurve(QEasingCurve::InOutQuad);
  connect(controlsAnimation_, &QPropertyAnimation::finished, this, [this] {
    if (controlsOpacity_->opacity() <= 0.01) controls_->hide();
  });
  controlsHideTimer_->start();
  if (!previewOwner_) setupAppServices();
  auto* playbackShortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
  playbackShortcut->setContext(Qt::WindowShortcut);
  playbackShortcut->setAutoRepeat(false);
  connect(playbackShortcut, &QShortcut::activated,
          this, &MainWindow::togglePlayback);
  auto* previousFrameShortcut = new QShortcut(QKeySequence(Qt::Key_D), this);
  previousFrameShortcut->setContext(Qt::WindowShortcut);
  connect(previousFrameShortcut, &QShortcut::activated,
          this, [this] { stepVideoFrame(true); });
  auto* nextFrameShortcut = new QShortcut(QKeySequence(Qt::Key_F), this);
  nextFrameShortcut->setContext(Qt::WindowShortcut);
  connect(nextFrameShortcut, &QShortcut::activated,
          this, [this] { stepVideoFrame(false); });
  for (int offset : {-10000, 10000}) {
    auto* shortcut = new QShortcut(QKeySequence(Qt::SHIFT |
        (offset < 0 ? Qt::Key_Left : Qt::Key_Right)), this);
    connect(shortcut, &QShortcut::activated, this, [this, offset] { seekBy(offset); });
  }
  // The application event filter already covers child widgets, including
  // the sliders. Installing a second one would dispatch some events twice.
  layoutControls();
  syncControlAvailability();
}

void MainWindow::connectSignals() {
  if (!previewOwner_) connectCaptureSignals();
  connectPlaybackSignals();
  connectPlaylistSignals();

  connect(videoStack_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(controls_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(yuvWidget_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(videoPreviewWidget_, &QWidget::customContextMenuRequested,
          this, &MainWindow::showVideoMenu);
  connect(nativeWidget_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(controlsHideTimer_, &QTimer::timeout,
          this, &MainWindow::updateControlsVisibility);
}

void MainWindow::toggleFullScreen() {
  if (isFullScreen()) {
    showNormal();
    showControlsTemporarily();
    unsetCursor();
  } else {
    showFullScreen();
    showControlsTemporarily();
  }
}

void MainWindow::showControlsTemporarily() {
  if (showingImage_ || videoStack_->currentWidget() == emptyMediaWidget_) {
    controlsAnimation_->stop();
    controlsOpacity_->setOpacity(0.0);
    controls_->hide();
    return;
  }
  controlsIdleTimeMs_ = 0;
  lastControlsCursorPosition_ = QCursor::pos();
  fadeControls(true);
  unsetCursor();
}

void MainWindow::updateControlsVisibility() {
  if (showingImage_) {
    controls_->hide();
    return;
  }
  if (!engine_.isReady()) {
    controlsIdleTimeMs_ = 0;
    fadeControls(true);
    return;
  }

  const QPoint cursor = QCursor::pos();
  const QRect videoRect(videoStack_->mapToGlobal(QPoint(0, 0)), videoStack_->size());
  const QRect windowRect(mapToGlobal(QPoint(0, 0)), size());
  const QRect controlsRect(controls_->mapToGlobal(QPoint(0, 0)), controls_->size());

  if (playbackRateMenu_->isVisible() || volumeSlider_->isVisible() || positionSlider_->isSliderDown() ||
      volumeSlider_->isSliderDown() || controlsRect.contains(cursor)) {
    controlsIdleTimeMs_ = 0;
  } else if (videoRect.contains(cursor) && videoStack_->underMouse()) {
    if (cursor == lastControlsCursorPosition_) {
      controlsIdleTimeMs_ += 100;
    } else {
      controlsIdleTimeMs_ = 0;
    }
  } else if (windowRect.contains(cursor)) {
    controlsIdleTimeMs_ += 100;
  } else {
    controlsIdleTimeMs_ = 3000;
  }

  fadeControls(controlsIdleTimeMs_ < 3000);
  lastControlsCursorPosition_ = cursor;
}

void MainWindow::fadeControls(bool visible) {
  if (showingImage_) {
    controlsAnimation_->stop();
    controlsOpacity_->setOpacity(0.0);
    controls_->hide();
    return;
  }
  const qreal target = visible ? 1.0 : 0.0;
  if (visible) {
    // The idle timer can make the bar visible after a list switch. Its prior
    // geometry may still be from the hidden image page's initial layout, so
    // size it at the exact moment it is shown rather than relying on a resize
    // event that may already have been processed.
    layoutControls();
    controls_->show();
    controls_->raise();
  }
  if (qFuzzyCompare(controlsOpacity_->opacity() + 1.0, target + 1.0) &&
      controlsAnimation_->state() != QAbstractAnimation::Running) {
    return;
  }
  if (controlsAnimation_->state() == QAbstractAnimation::Running &&
      qFuzzyCompare(controlsAnimation_->endValue().toReal() + 1.0, target + 1.0)) {
    return;
  }
  controlsAnimation_->stop();
  controlsAnimation_->setStartValue(controlsOpacity_->opacity());
  controlsAnimation_->setEndValue(target);
  controlsAnimation_->start();
  if (!visible && isFullScreen()) setCursor(Qt::BlankCursor);
}

void MainWindow::layoutControls() {
  if (!videoStack_ || !controls_) return;
  if (QLayout* layout = videoStack_->parentWidget()
                            ? videoStack_->parentWidget()->layout() : nullptr) {
    layout->activate();
  }
  const int margin = std::clamp(videoStack_->width() / 40, 14, 40);
  constexpr int height = 40;
  controls_->setGeometry(margin, std::max(0, videoStack_->height() - height - 16),
                         videoStack_->width() - 2 * margin, height);
  controls_->layout()->activate();
  controls_->raise();
  const int center = muteButton_->mapTo(videoStack_, QPoint(muteButton_->width() / 2, 0)).x();
  volumeSlider_->move(center - volumeSlider_->width() / 2,
                      controls_->y() - volumeSlider_->height() - 4);
  if (volumeSlider_->isVisible()) volumeSlider_->raise();
  layoutNotices();
  if (videoInfoLabel_ && videoInfoLabel_->isVisible()) {
    videoInfoLabel_->move(
        std::max(16, videoStack_->width() - videoInfoLabel_->width() - 16), 16);
    videoInfoLabel_->raise();
  }
}

void MainWindow::layoutNotices() {
  constexpr int kLeftMargin = 16;
  constexpr int kTopMargin = 16;
  constexpr int kSpacing = 8;
  int top = kTopMargin;
  const auto place = [&top, kLeftMargin, kSpacing](QWidget* notice) {
    if (!notice || !notice->isVisible()) return;
    notice->move(kLeftMargin, top);
    notice->raise();
    top += notice->height() + kSpacing;
  };
  place(fpsLabel_);
  place(volumeNotice_);
  place(recordNotice_);
}

void MainWindow::showVolumeNotice(int value) {
  volumeNotice_->setText(tr("Volume: %1%").arg(value));
  volumeNotice_->adjustSize();
  volumeNotice_->show();
  layoutNotices();
  volumeNoticeTimer_->start();
}

void MainWindow::updateFpsVisibility() {
  if (!fpsLabel_) return;
  // The counter measures rendered OpenGL frames only. It has no useful
  // reading on still previews, native video, or a paused player.
  fpsLabel_->setVisible(showFps_ && videoStack_->currentWidget() == yuvWidget_ &&
                        renderedFps_ > 0 && engine_.isPlaying());
  layoutNotices();
}

void MainWindow::updateVideoInfoVisibility() {
  if (!videoInfoLabel_ || !videoMetadataLoader_) return;
  const int currentIndex = playlistModel_ ? playlistModel_->currentIndex() : -1;
  if (!showVideoInfo_ || showingImageList_ || currentIndex < 0) {
    videoInfoLabel_->hide();
    return;
  }

  const QString path = playlistModel_->fileAt(currentIndex);
  if (path.isEmpty()) {
    videoInfoLabel_->hide();
    return;
  }

  const QFileInfo file(path);
  QStringList lines{
      tr("Path: %1").arg(file.absoluteFilePath()),
      tr("File size: %1").arg(Format::fileSize(file.size()))};
  const auto iterator = videoInfoCache_.constFind(path);
  if (iterator == videoInfoCache_.cend()) {
    lines << tr("Reading video information…");
    videoMetadataLoader_->request(path);
  } else {
    const VideoInfo& info = iterator.value();
    if (info.width > 0 && info.height > 0)
      lines << tr("Resolution: %1 × %2").arg(info.width).arg(info.height);
    if (info.frameRate > 0.0)
      lines << tr("Frame rate: %1 FPS").arg(info.frameRate, 0, 'f', 3);
    if (!info.codec.isEmpty())
      lines << tr("Codec: %1").arg(info.codec.toUpper());
    if (!info.pixelFormat.isEmpty())
      lines << tr("Pixel format: %1").arg(info.pixelFormat);
    if (info.bitRate > 0)
      lines << tr("Bit rate: %1 Mbps").arg(info.bitRate / 1000000.0, 0, 'f', 2);
    if (info.durationMs > 0)
      lines << tr("Duration: %1").arg(Format::time(info.durationMs));
  }

  videoInfoLabel_->setMaximumWidth(
      std::clamp(videoStack_->width() / 2, 280, 460));
  videoInfoLabel_->setText(lines.join(QLatin1Char('\n')));
  videoInfoLabel_->adjustSize();
  videoInfoLabel_->show();
  videoInfoLabel_->move(
      std::max(16, videoStack_->width() - videoInfoLabel_->width() - 16), 16);
  videoInfoLabel_->raise();
}

void MainWindow::syncControlAvailability() {
  const bool hasMedia = engine_.isReady();
  const bool hasPlaylistItem = playlistModel_ && playlistModel_->rowCount() > 0;
  const bool hasSelectedVideo = !showingImageList_ && playlistModel_ &&
                                playlistModel_->currentIndex() >= 0;
  openPreviewAction_->setEnabled(showingImage_ || hasSelectedVideo);
  playButton_->setEnabled(hasMedia || hasPlaylistItem);
  muteButton_->setEnabled(hasSelectedVideo || hasMedia);
  positionSlider_->setEnabled(hasSelectedVideo || hasMedia);
  volumeSlider_->setEnabled(hasSelectedVideo || hasMedia);
}
