#include "MainWindow.h"

#include "ImageViewerWindow.h"
#include "MediaFiles.h"
#include "GlobalShortcut.h"
#include <QKeySequenceEdit>
#include <QDialogButtonBox>
#include "VideoStill.h"
#include "FolderScanner.h"
#include "PlaylistModel.h"
#include "PlaylistPanel.h"
#include "ScreenSelectionOverlay.h"
#include "ScreenRecordSetupDialog.h"
#include "VideoPreviewLoader.h"
#include "VideoMetadataLoader.h"
#include "YuvOpenGLWidget.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCursor>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDirIterator>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QPushButton>
#include <QPropertyAnimation>
#include <QPixmap>
#include <QRandomGenerator>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QSet>
#include <QShortcut>
#include <QSlider>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>

#ifdef Q_OS_WIN
#include <basetsd.h>
typedef SSIZE_T ssize_t;
#endif
extern "C" {
#include <libvlc.h>
#include <libvlc_renderer_discoverer.h>
#include <libvlc_media.h>
#include <libvlc_media_player.h>
}

namespace {

// QSlider's drawable track does not span its complete widget width: native
// styles reserve space for the handle at both ends. Use the same geometry as
// the style's click handling so timeline hover and seek agree exactly.
int sliderValueAt(const QSlider* slider, int x) {
  QStyleOptionSlider option;
  option.initFrom(slider);
  option.orientation = slider->orientation();
  option.minimum = slider->minimum();
  option.maximum = slider->maximum();
  option.sliderPosition = slider->sliderPosition();
  option.sliderValue = slider->value();
  option.singleStep = slider->singleStep();
  option.pageStep = slider->pageStep();
  option.upsideDown = slider->invertedAppearance();
  if (option.orientation == Qt::Horizontal && option.direction == Qt::RightToLeft)
    option.upsideDown = !option.upsideDown;
  const QRect groove = slider->style()->subControlRect(
      QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, slider);
  const QRect handle = slider->style()->subControlRect(
      QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, slider);
  const int minimum = groove.x();
  const int maximum = groove.right() - handle.width() + 1;
  const int span = std::max(1, maximum - minimum);
  // `position` denotes the handle's left edge. Align its center with the
  // pointer so a click lands visually under the mouse rather than one half
  // handle width to the right.
  const int position = std::clamp(x - handle.width() / 2, minimum, maximum) - minimum;
  return QStyle::sliderValueFromPosition(slider->minimum(), slider->maximum(),
                                         position, span, option.upsideDown);
}

QString screenshotDirectory() {
  const QString pictures = QSettings().value("paths/pictures", QStandardPaths::writableLocation(
      QStandardPaths::PicturesLocation)).toString();
  return QDir(pictures.isEmpty() ? QDir::homePath() : pictures)
      .filePath(QStringLiteral("AsterViewX Screenshots"));
}

QString recordingDirectory() {
  const QString movies = QSettings().value("paths/movies", QStandardPaths::writableLocation(
      QStandardPaths::MoviesLocation)).toString();
  return QDir(movies.isEmpty() ? QDir::homePath() : movies)
      .filePath(QStringLiteral("AsterViewX Recordings"));
}

QString formattedFileSize(qint64 bytes) {
  static const char* units[] = {"B", "KB", "MB", "GB", "TB"};
  double value = std::max<qint64>(0, bytes);
  int unit = 0;
  while (value >= 1024.0 && unit < 4) {
    value /= 1024.0;
    ++unit;
  }
  const int precision = unit == 0 ? 0 : (value < 10.0 ? 2 : 1);
  return QStringLiteral("%1 %2").arg(value, 0, 'f', precision)
      .arg(QString::fromLatin1(units[unit]));
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : CommonWindow(parent) {
  buildUi();
  connectSignals();
  setAcceptDrops(true);
  resize(1100, 700);
  setWindowTitle(tr("AsterViewX"));
  qApp->installEventFilter(this);
  restoreSettings();
  loadSavedScreenshots();
  loadSavedRecordings();
}

void MainWindow::openMediaFiles(const QStringList& files) {
  startupSelectionPending_ = false;
  QStringList videos;
  QStringList images;
  QStringList directories;
  QString subtitle;
  for (const QString& file : files) {
    const QFileInfo info(file);
    if (info.isDir()) {
      directories.append(info.absoluteFilePath());
      continue;
    }
    const QString suffix = info.suffix().toLower();
    if (QStringList{"srt", "ass", "ssa", "vtt", "sub", "idx"}.contains(suffix))
      subtitle = file;
    else if (PlaylistModel::isSupportedImage(file)) images << file;
    else videos << file;
  }
  if (!videos.isEmpty()) addToPlaylist(videos, true);
  if (!subtitle.isEmpty()) loadSubtitle(subtitle);
  if (!images.isEmpty()) addToImageList(images, true);
  // A directory opens the same way from a drop or the command line. Don't
  // let a later scan steal the focus of a file opened in the same request.
  const bool showFirst = videos.isEmpty() && images.isEmpty() && subtitle.isEmpty();
  directories.removeDuplicates();
  for (const auto& directory : directories) {
    scanFolder(directory, false, showFirst && playlistModel_->rowCount() == 0);
    scanFolder(directory, true, showFirst && imageModel_->rowCount() == 0);
  }
}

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

void MainWindow::buildUi() {
  auto* root = new QWidget(this);
  auto* rootLayout = new QHBoxLayout(root);
  rootLayout->setContentsMargins(0, 0, 0, 0);
  rootLayout->setSpacing(0);

  videoStack_ = new QStackedWidget(root);
  videoStack_->setStyleSheet("background: black;");
  videoStack_->setContextMenuPolicy(Qt::CustomContextMenu);
  videoStack_->setMouseTracking(true);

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
  emptyMediaWidget_->setObjectName("welcome");
  emptyMediaWidget_->setStyleSheet(
      "QWidget#welcome { background: #14151a; }"
      "QWidget#welcome QLabel { background: transparent; color: #a6abb9; font-size: 14px; }"
      "QWidget#welcome QLabel#brand { color: #f1f3ff; font-size: 28px; font-weight: 600; }"
      "QWidget#welcome QPushButton { color: #f1f3ff; background: #292c35; border: 1px solid #383b45;"
      " border-radius: 7px; padding: 8px 14px; font-size: 14px; }"
      "QWidget#welcome QPushButton:hover { background: #3a3e4c; }"
      "QWidget#welcome QPushButton#openMedia { background: #536bf3; border-color: #536bf3; }"
      "QWidget#welcome QPushButton#openMedia:hover { background: #657cfb; }");
  auto* welcome = new QVBoxLayout(emptyMediaWidget_);
  welcome->setSpacing(12);
  welcome->addStretch();
  auto* brand = new QLabel(tr("AsterViewX"), emptyMediaWidget_);
  brand->setObjectName("brand");
  welcome->addWidget(brand, 0, Qt::AlignHCenter);
  welcome->addWidget(new QLabel(tr("拖入视频、图片或文件夹即可打开"), emptyMediaWidget_), 0, Qt::AlignHCenter);
  welcome->addSpacing(10);
  auto* actions = new QHBoxLayout;
  actions->setSpacing(10);
  actions->addStretch();
  const auto addActionButton = [&](const QString& text, const QString& icon,
                                   void (MainWindow::*handler)()) {
    auto* button = new QPushButton(QIcon(":/player-icons/" + icon + ".svg"), text, emptyMediaWidget_);
    button->setCursor(Qt::PointingHandCursor);
    button->setIconSize(QSize(20, 20));
    connect(button, &QPushButton::clicked, this, handler);
    actions->addWidget(button);
    return button;
  };
  addActionButton(tr("打开文件"), "folder", &MainWindow::openFiles)->setObjectName("openMedia");
  homeRecordButton_ = addActionButton(tr("录屏"), "record", &MainWindow::recordScreenArea);
  addActionButton(tr("截图"), "capture", &MainWindow::takeScreenShot);
  addActionButton(tr("媒体库"), "playlist", &MainWindow::togglePlaylistPanel);
  actions->addStretch();
  welcome->addLayout(actions);
  welcome->addStretch();
  emptyMediaWidget_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(emptyMediaWidget_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  imageViewer_ = new ImageViewerWindow(videoStack_);
  videoPreviewLoader_ = new VideoPreviewLoader(this);
  timelinePreviewLoader_ = new VideoPreviewLoader(this);
  videoMetadataLoader_ = new VideoMetadataLoader(this);
  imageViewer_->setContextMenuPolicy(Qt::CustomContextMenu);
  videoStack_->addWidget(yuvWidget_);
  videoStack_->addWidget(videoPreviewWidget_);
  videoStack_->addWidget(nativeWidget_);
  videoStack_->addWidget(emptyMediaWidget_);
  videoStack_->addWidget(imageViewer_);

  // Overlay controls keep the video unobstructed while playing, like the
  // player controller.
  controls_ = new QWidget(videoStack_);
  controls_->setObjectName("controls");
  controls_->setAttribute(Qt::WA_StyledBackground);
  controls_->setContextMenuPolicy(Qt::CustomContextMenu);
  controls_->setStyleSheet(
      "#controls { background-color: #2b2d33; border: 1px solid #3b3e46;"
      " border-radius: 10px; color: white; }"
      "QPushButton#videoControlButton { border: none; border-radius: 16px;"
      " background: transparent; min-width: 32px; max-width: 32px;"
      " min-height: 32px; max-height: 32px; }"
      "QPushButton#videoControlButton:hover { background: rgba(255, 255, 255, 32); }"
      "QPushButton#videoControlButton:pressed { background: rgba(255, 255, 255, 54); }"
      "QSlider { padding-left: 10px; padding-right: 10px; background: transparent; }"
      "QSlider::groove:horizontal { height: 4px; border: none; border-radius: 2px;"
      " background: transparent; }"
      "QSlider::sub-page:horizontal { border-radius: 2px;"
      " background: qlineargradient(spread:pad, x1:0, y1:0, x2:1, y2:0,"
      " stop:0 #8793ff, stop:1 #4ec8fc); }"
      "QSlider::add-page:horizontal { border: none; border-radius: 2px;"
      " background: rgba(255, 255, 255, 62); }"
      "QSlider::handle:horizontal { width: 12px; height: 12px; margin: -4px 0;"
      " border-radius: 6px; background: #ffffff; }"
      "QSlider::groove:horizontal:disabled { height: 4px; border-radius: 2px;"
      " background: transparent; }"
      "QSlider::sub-page:horizontal:disabled { border-radius: 2px;"
      " background: qlineargradient(spread:pad, x1:0, y1:0, x2:1, y2:0,"
      " stop:0 #8793ff, stop:1 #4ec8fc); }"
      "QSlider::add-page:horizontal:disabled { border-radius: 2px;"
      " background: rgba(255, 255, 255, 62); }"
      "QSlider::handle:horizontal:disabled { width: 12px; height: 12px;"
      " margin: -4px 0; border-radius: 6px; background: #ffffff; }"
      "QLabel { background: transparent; color: rgba(255, 255, 255, 230); font-size: 12px; }");
  auto* controlsLayout = new QHBoxLayout(controls_);
  controlsLayout->setContentsMargins(10, 8, 10, 8);
  controlsLayout->setSpacing(4);

  previousMediaButton_ = new QPushButton(controls_);
  playButton_ = new QPushButton(controls_);
  nextMediaButton_ = new QPushButton(controls_);
  muteButton_ = new QPushButton(controls_);
  recordButton_ = new QPushButton(controls_);
  playlistButton_ = new QPushButton(controls_);

  const auto setControlIcon = [](QPushButton* button, const QString& icon,
                                 const QString& tooltip) {
    button->setObjectName("videoControlButton");
    button->setIcon(QIcon(icon));
    button->setIconSize(QSize(18, 18));
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
  };
  setControlIcon(previousMediaButton_, ":/player-icons/previous.svg", tr("Previous video"));
  setControlIcon(playButton_, ":/player-icons/play.svg", tr("Play"));
  setControlIcon(nextMediaButton_, ":/player-icons/next.svg", tr("Next video"));
  setControlIcon(muteButton_, ":/player-icons/volume.svg", tr("Mute"));
  setControlIcon(recordButton_, ":/player-icons/record.svg", tr("Record screen"));
  recordButton_->setAccessibleName(tr("Record screen"));
  setControlIcon(playlistButton_, ":/player-icons/playlist.svg", tr("Media list"));

  positionSlider_ = new QSlider(Qt::Horizontal, controls_);
  positionSlider_->setRange(0, 1000);
  positionSlider_->setMinimumWidth(90);
  positionSlider_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  positionSlider_->setMouseTracking(true);
  volumeSlider_ = new QSlider(Qt::Horizontal, controls_);
  volumeSlider_->setRange(0, 100);
  volumeSlider_->setValue(90);
  volumeSlider_->setFixedWidth(82);
  timeLabel_ = new QLabel("00:00 / 00:00", controls_);
  timeLabel_->setMinimumWidth(94);
  rendererCombo_ = new QComboBox(controls_);
  rendererCombo_->addItem(tr("OpenGL YUV"));
  rendererCombo_->addItem(tr("VLC native"));
  rendererCombo_->hide();
  autoPlayCheck_ = new QCheckBox(tr("Auto play"), controls_);
  autoPlayCheck_->setChecked(true);
  autoPlayCheck_->hide();

  controlsLayout->addWidget(previousMediaButton_);
  controlsLayout->addWidget(playButton_);
  controlsLayout->addWidget(nextMediaButton_);
  controlsLayout->addWidget(timeLabel_);
  controlsLayout->addWidget(positionSlider_, 1);
  controlsLayout->addWidget(muteButton_);
  controlsLayout->addWidget(volumeSlider_);
  controlsLayout->addWidget(recordButton_);
  controlsLayout->addWidget(playlistButton_);

  rootLayout->addWidget(videoStack_, 1);
  playlistModel_ = new PlaylistModel(this);
  imageModel_ = new PlaylistModel(this);
  playlistSeparator_ = new QFrame(root);
  playlistSeparator_->setObjectName(QStringLiteral("playlistSeparator"));
  playlistSeparator_->setFixedWidth(1);
  playlistSeparator_->setStyleSheet(
      QStringLiteral("#playlistSeparator { background: #343740; border: none; }"));
  playlistSeparator_->hide();
  rootLayout->addWidget(playlistSeparator_);
  playlistPanel_ = new PlaylistPanel(playlistModel_, root);
  playlistPanel_->setScreenshotDirectory(screenshotDirectory());
  playlistPanel_->setRecordingDirectory(recordingDirectory());
  captureDirectories_ = QSettings().value("screenRecord/locations").toStringList();
  playlistPanel_->setCaptureDirectories(captureDirectories_);
  playlistPanel_->setImageListActive(false);
  playlistPanel_->hide();
  rootLayout->addWidget(playlistPanel_);
  setWindowContent(root);

  recordNotice_ = new QLabel(videoStack_);
  recordNotice_->setStyleSheet("background: rgba(28, 31, 38, 224); color: white; border-radius: 6px; padding: 8px 12px; font-size: 12px;");
  recordNotice_->hide();
  volumeNotice_ = new QLabel(videoStack_);
  volumeNotice_->setAttribute(Qt::WA_TransparentForMouseEvents);
  volumeNotice_->setStyleSheet(
      "background: rgba(28, 31, 38, 224); color: white; border-radius: 6px;"
      " padding: 8px 12px; font-size: 13px; font-weight: 600;");
  volumeNotice_->hide();
  fpsLabel_ = new QLabel(QStringLiteral("FPS --"), videoStack_);
  fpsLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  fpsLabel_->setStyleSheet(
      "background: rgba(0, 0, 0, 150); color: #7dff9b;"
      " border-radius: 4px; padding: 4px 8px;"
      " font-family: Consolas; font-size: 12px; font-weight: 600;");
  fpsLabel_->adjustSize();
  fpsLabel_->move(16, 16);
  fpsLabel_->hide();
  videoInfoLabel_ = new QLabel(videoStack_);
  videoInfoLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  videoInfoLabel_->setTextInteractionFlags(Qt::NoTextInteraction);
  videoInfoLabel_->setWordWrap(true);
  videoInfoLabel_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  videoInfoLabel_->setStyleSheet(
      "background: rgba(20, 22, 27, 210); color: rgba(255, 255, 255, 225);"
      " border: 1px solid rgba(255, 255, 255, 35); border-radius: 6px;"
      " padding: 8px 10px; font-size: 12px;");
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
  timelinePreview_->setFixedSize(200, 114);
  timelinePreview_->setStyleSheet(
      "background: #17191e; border: 1px solid rgba(255, 255, 255, 55);");
  timelinePreviewImage_ = new QLabel(timelinePreview_);
  timelinePreviewImage_->setAlignment(Qt::AlignCenter);
  timelinePreviewImage_->setGeometry(1, 1, 198, 112);
  timelinePreviewImage_->setStyleSheet("border: none; background: black;");
  timelinePreviewTime_ = new QLabel(QStringLiteral("00:00"), timelinePreview_);
  timelinePreviewTime_->setAlignment(Qt::AlignCenter);
  timelinePreviewTime_->setGeometry(68, 88, 64, 20);
  timelinePreviewTime_->setStyleSheet(
      "border: none; border-radius: 4px; background: rgba(0, 0, 0, 150);"
      " color: white; font-size: 11px; padding: 1px 5px;");
  timelinePreviewTime_->raise();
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

  controlsHideTimer_ = new QTimer(this);
  controlsHideTimer_->setInterval(100);
  controlsOpacity_ = new QGraphicsOpacityEffect(controls_);
  controlsOpacity_->setOpacity(1.0);
  controls_->setGraphicsEffect(controlsOpacity_);
  controlsAnimation_ = new QPropertyAnimation(controlsOpacity_, "opacity", this);
  controlsAnimation_->setDuration(300);
  controlsAnimation_->setEasingCurve(QEasingCurve::InOutQuad);
  connect(controlsAnimation_, &QPropertyAnimation::finished, this, [this] {
    if (controlsOpacity_->opacity() <= 0.01) controls_->hide();
  });
  controlsHideTimer_->start();
  settingsSaveTimer_ = new QTimer(this);
  settingsSaveTimer_->setSingleShot(true);
  settingsSaveTimer_->setInterval(350);
  connect(settingsSaveTimer_, &QTimer::timeout, this, &MainWindow::saveSettings);
  auto* openShortcut = new QShortcut(QKeySequence::Open, this);
  connect(openShortcut, &QShortcut::activated, this, &MainWindow::openFiles);
  auto* searchShortcut = new QShortcut(QKeySequence::Find, this);
  connect(searchShortcut, &QShortcut::activated, this, [this] {
    if (!playlistPanel_->isVisible()) togglePlaylistPanel();
    playlistPanel_->focusSearch();
  });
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
  const QSettings settings;
  QKeySequence shortcut(settings.value("screenshot/key", "Ctrl+Shift+A").toString(),
                        QKeySequence::PortableText);
  if (!GlobalShortcut::supported(shortcut) || shortcut == QKeySequence(QKeySequence::Open) ||
      shortcut == QKeySequence(QKeySequence::Find)) shortcut = QKeySequence("Ctrl+Shift+A");
  screenshotShortcut_ = new QShortcut(shortcut, this);
  screenshotShortcut_->setContext(Qt::ApplicationShortcut);
  screenshotShortcut_->setAutoRepeat(false);
  connect(screenshotShortcut_, &QShortcut::activated, this, &MainWindow::takeScreenShot);
  globalScreenshot_ = new GlobalShortcut(this);
  connect(globalScreenshot_, &GlobalShortcut::triggered, this, &MainWindow::takeScreenShot);
  if (settings.value("screenshot/global", false).toBool()) {
    if (globalScreenshot_->setSequence(shortcut)) screenshotShortcut_->setEnabled(false);
    else QTimer::singleShot(0, this, [this] {
      showRecordNotice(tr("Screenshot shortcut in use. Available inside AsterViewX only."));
    });
  }
  // The application event filter already covers child widgets, including
  // the sliders. Installing a second one would dispatch some events twice.
  layoutControls();
  syncControlAvailability();
}

void MainWindow::connectSignals() {
  connect(previousMediaButton_, &QPushButton::clicked, this, &MainWindow::previousMedia);
  connect(nextMediaButton_, &QPushButton::clicked, this, &MainWindow::nextMedia);
  connect(playButton_, &QPushButton::clicked, this, &MainWindow::togglePlayback);
  connect(playlistButton_, &QPushButton::clicked, this, &MainWindow::togglePlaylistPanel);
  connect(recordButton_, &QPushButton::clicked, this, &MainWindow::recordScreenArea);
  connect(&screenRecorder_, &ScreenRecorderService::recordingStarted, this, [this] {
    if (screenSelectionOverlay_) screenSelectionOverlay_->setRecording(true);
    homeRecordButton_->setText(tr("停止录屏"));
    recordButton_->setIcon(QIcon(":/player-icons/stop.svg"));
    recordButton_->setToolTip(tr("Stop screen recording"));
  });
  connect(&screenRecorder_, &ScreenRecorderService::recordingPaused, this, [this](bool paused) {
    if (screenSelectionOverlay_) screenSelectionOverlay_->setPaused(paused);
  });
  connect(&screenRecorder_, &ScreenRecorderService::recordingFinished, this,
          [this](const QString& path) {
            restoreRecordingControls();
            const QFileInfo file(path);
            const bool gif = file.suffix().compare("gif", Qt::CaseInsensitive) == 0;
            const QString canonical = file.canonicalPath();
            const QString dir = canonical.isEmpty() ? file.absolutePath() : canonical;
            const QString defaultDir = gif ? screenshotDirectory() : recordingDirectory();
            if (dir != defaultDir && !captureDirectories_.contains(dir)) {
              captureDirectories_.append(dir);
              QSettings().setValue("screenRecord/locations", captureDirectories_);
              playlistPanel_->setCaptureDirectories(captureDirectories_);
            }
            if (gif) {
              imageModel_->prependFiles({path}, false, true);
              showRecordNotice(tr("GIF saved: %1").arg(path));
            } else {
              addToPlaylist({path}, !closeWhenSaved_);
              showRecordNotice(tr("Recording saved: %1").arg(path));
            }
          });
  connect(&screenRecorder_, &ScreenRecorderService::recordingCancelled,
          this, &MainWindow::restoreRecordingControls);
  connect(&screenRecorder_, &ScreenRecorderService::recordingFailed, this,
          [this](const QString& message) {
            closeWhenSaved_ = false;
            restoreRecordingControls();
            QMessageBox::warning(this, tr("Screen recording"), message);
          });
  connect(muteButton_, &QPushButton::clicked, this, [this] {
    engine_.toggleMute();
    volumeSlider_->setValue(engine_.volume());
  });
  connect(volumeSlider_, &QSlider::valueChanged, this, &MainWindow::updateVolume);
  connect(rendererCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
          this, &MainWindow::switchRenderer);
  connect(positionSlider_, &QSlider::sliderPressed, this, &MainWindow::beginSeek);
  connect(positionSlider_, &QSlider::sliderReleased, this, &MainWindow::finishSeek);

  connect(&engine_, &VideoEngine::frameReady, this, [this](quint64 generation, VideoFramePtr frame) {
    // A paused libVLC decoder can still have queued frames. They belong to
    // the previous player session and must never overwrite FFmpeg's static
    // preview for the newly selected video.
    if (generation == activeVideoFrameGeneration_)
      yuvWidget_->present(std::move(frame));
  });
  connect(&engine_, &VideoEngine::firstFrame, this, [this](quint64 generation) {
    if (generation == activeVideoFrameGeneration_) vlcPlaybackStarted_ = true;
    const int currentIndex = playlistModel_->currentIndex();
    if (!waitingForPlaybackFrame_ || generation != activeVideoFrameGeneration_ ||
        showingImageList_ || currentIndex < 0 ||
        engine_.currentFile() != playlistModel_->fileAt(currentIndex))
      return;
    const bool pauseAfterFirstFrame = pauseWhenPlaybackStarts_;
    playbackStarting_ = false;
    pauseWhenPlaybackStarts_ = false;
    waitingForPlaybackFrame_ = false;
    showingStaticVideoPreview_ = false;
    videoStack_->setCurrentWidget(engine_.renderMode() == VideoEngine::RenderMode::OpenGL
                                      ? static_cast<QWidget*>(yuvWidget_)
                                      : nativeWidget_);
    layoutControls();
    if (pauseAfterFirstFrame) engine_.pause();
  });
  connect(yuvWidget_, &YuvOpenGLWidget::initializationFailed, this, [this] {
    if (!openGlAvailable_) return;
    openGlAvailable_ = false;
    rendererCombo_->setCurrentIndex(1);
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
  connect(videoPreviewLoader_, &VideoPreviewLoader::previewReady, this,
          [this](quint64 requestId, const QString& path, VideoFramePtr frame) {
            if (!showingStaticVideoPreview_ || requestId != videoPreviewRequestId_ ||
                path != selectedVideoFile() || !frame) return;
            videoPreviewPath_ = path;
            previewTimeUs_ = frame->presentationUs;
            videoPreviewWidget_->present(frame->toImage());
            videoStack_->setCurrentWidget(videoPreviewWidget_);
            if (stepPending_) {
              stepPending_ = false;
              // Restoring uses the frame at or before an integer millisecond.
              // Round up so a timestamp like 5.033333 s survives a round trip.
              const qint64 timeMs = (previewTimeUs_ + 999) / 1000;
              resumePositions_[path] = timeMs;
              setVideoTimeline(timeMs, playlistModel_->durationAt(playlistModel_->currentIndex()));
              if (extraSteps_ != 0) {
                const bool backward = extraSteps_ < 0;
                extraSteps_ += backward ? 1 : -1;
                stepVideoFrame(backward);
              }
            }
          }, Qt::QueuedConnection);
  connect(videoPreviewLoader_, &VideoPreviewLoader::previewFailed, this,
          [this](quint64 requestId, const QString& path, const QString& error) {
            if (requestId != videoPreviewRequestId_ || path != selectedVideoFile()) return;
            stepPending_ = false;
            extraSteps_ = 0;
            showRecordNotice(tr("Unable to load preview: %1 (%2)")
                                 .arg(QFileInfo(path).fileName(), error));
          }, Qt::QueuedConnection);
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
              const QSize frameSize = image.size();
              timelinePreview_->setFixedSize(frameSize.width() + 2,
                                              frameSize.height() + 2);
              timelinePreviewImage_->setGeometry(QRect(QPoint(1, 1), frameSize));
              const int timeWidth = std::min(64, std::max(48, frameSize.width() - 8));
              timelinePreviewTime_->setGeometry(
                  (timelinePreview_->width() - timeWidth) / 2,
                  std::max(4, timelinePreview_->height() - 26), timeWidth, 20);
              timelinePreviewImage_->setPixmap(QPixmap::fromImage(image));
              timelinePreviewTime_->raise();
              positionTimelinePreview();
            }
          }, Qt::QueuedConnection);
  connect(videoMetadataLoader_, &VideoMetadataLoader::durationReady, this,
          [this](const QString& path, qint64 durationMs) {
            const int row = playlistModel_->indexOf(path);
            if (row >= 0) {
              playlistModel_->setDuration(row, durationMs);
              if (row == playlistModel_->currentIndex() && !showingImageList_) {
                const qint64 timeMs = !showingStaticVideoPreview_ && engine_.currentFile() == path
                                          ? std::max<qint64>(0, engine_.time())
                                          : resumePositions_.value(path, 0);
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
  connect(&engine_, &VideoEngine::stateChanged, this, &MainWindow::updateState);
  connect(&engine_, &VideoEngine::loaded, this, [this](const QString& file) {
    Q_UNUSED(file);
    syncControlAvailability();
    showControlsTemporarily();
  });
  connect(&engine_, &VideoEngine::loadFailed, this, [this](const QString& message) {
    playbackStarting_ = false;
    pauseWhenPlaybackStarts_ = false;
    syncControlAvailability();
    QMessageBox::critical(this, tr("Load failed"), message);
  });
  connect(&engine_, &VideoEngine::errorOccurred, this, [this](const QString& message) {
    playbackStarting_ = false;
    pauseWhenPlaybackStarts_ = false;
    QMessageBox::warning(this, tr("Playback error"), message);
  });
  connect(&engine_, &VideoEngine::playbackEnded, this, &MainWindow::handlePlaybackEnded);
  connect(playlistModel_, &PlaylistModel::currentIndexChanged, this, [this] {
    syncControlAvailability();
    updateVideoInfoVisibility();
    if (playlistPanel_->isVisible()) playlistPanel_->scrollToCurrent();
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
  connect(playlistPanel_, &PlaylistPanel::addFilesRequested, this, &MainWindow::openFiles);
  connect(playlistPanel_, &PlaylistPanel::addFolderRequested, this, &MainWindow::addFolder);
  connect(playlistPanel_, &PlaylistPanel::previewRequested,
          this, &MainWindow::previewVideoIndex);
  connect(playlistPanel_, &PlaylistPanel::playRequested, this,
          [this](int row) { if (showingImageList_) showImageIndex(row); else playPlaylistIndex(row); });
  connect(playlistPanel_, &PlaylistPanel::removeRequested, this, &MainWindow::removePlaylistItems);
  connect(playlistPanel_, &PlaylistPanel::clearRequested, this, [this] {
    if (showingImageList_) imageModel_->clear(); else clearPlaylist();
  });
  connect(playlistPanel_, &PlaylistPanel::closeRequested, this, &MainWindow::togglePlaylistPanel);
  connect(playlistPanel_, &PlaylistPanel::playModeChanged, this, [this](int mode) {
    playMode_ = static_cast<PlayMode>(std::clamp(mode, 0, 3));
    if (!restoringSettings_) scheduleSaveSettings();
  });
  connect(playlistPanel_, &PlaylistPanel::favoriteChanged,
          this, &MainWindow::scheduleSaveSettings);
  connect(playlistPanel_, &PlaylistPanel::listModeRequested, this, &MainWindow::setListMode);
  connect(imageViewer_, &ImageViewerWindow::openImagesRequested, this,
          [this](const QStringList& files) { addToImageList(files, true); });
  connect(imageViewer_, &ImageViewerWindow::mediaListRequested,
          this, &MainWindow::togglePlaylistPanel);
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

  connect(videoStack_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(controls_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(yuvWidget_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(videoPreviewWidget_, &QWidget::customContextMenuRequested,
          this, &MainWindow::showVideoMenu);
  connect(nativeWidget_, &QWidget::customContextMenuRequested, this, &MainWindow::showVideoMenu);
  connect(controlsHideTimer_, &QTimer::timeout,
          this, &MainWindow::updateControlsVisibility);
}

void MainWindow::openFiles() {
  const QStringList files = QFileDialog::getOpenFileNames(
      this, tr("Open media"), QString(),
      tr("Media files (*.mp4 *.mkv *.mov *.avi *.webm *.flv *.m4v *.ts *.mts *.mpeg *.mpg *.wmv *.jpg *.jpeg *.png *.gif *.bmp *.webp *.tif *.tiff *.heic *.heif);;Video files (*.mp4 *.mkv *.mov *.avi *.webm *.flv *.m4v *.ts *.mts *.mpeg *.mpg *.wmv);;Image files (*.jpg *.jpeg *.png *.gif *.bmp *.webp *.tif *.tiff *.heic *.heif);;All files (*)"));
  if (!files.isEmpty()) openMediaFiles(files);
}

void MainWindow::openImages(const QStringList& files) {
  addToImageList(files, true);
}

void MainWindow::addFolder() {
  const QString directory = QFileDialog::getExistingDirectory(
      this, showingImageList_ ? tr("Add image folder") : tr("Add video folder"));
  if (directory.isEmpty()) return;
  scanFolder(directory, showingImageList_,
             showingImageList_ ? imageModel_->rowCount() == 0
                               : playlistModel_->rowCount() == 0);
}

void MainWindow::scanFolder(const QString& directory, bool images, bool showFirstAdded) {
  auto* scanner = new FolderScanner(directory, images, this);
  folderScanners_.insert(scanner);
  // Delivery to this QObject is queued, so all model mutations happen on the
  // GUI thread in 256-item batches instead of while the directory is scanned.
  connect(scanner, &FolderScanner::pathsFound, this,
          [this, scanner, images, showFirstAdded](const QStringList& paths) {
            if (!folderScanners_.contains(scanner)) return;
            PlaylistModel* model = images ? imageModel_ : playlistModel_;
            const int first = model->addFiles(paths, false, images);
            if (first < 0) return;
            syncControlAvailability();
            if (showFirstAdded && model->currentIndex() == first) {
              if (images) showImageIndex(first);
              else playPlaylistIndex(first, false);
            } else if (playlistPanel_->isVisible() && showingImageList_ == images) {
              playlistPanel_->scrollToCurrent();
            }
          });
  connect(scanner, &QThread::finished, this, [this, scanner] {
    folderScanners_.remove(scanner);
  });
  connect(scanner, &QThread::finished, scanner, &QObject::deleteLater);
  scanner->start(QThread::LowPriority);
}

void MainWindow::addToPlaylist(const QStringList& files, bool playFirstAdded) {
  const int added = playlistModel_->addFiles(files);
  const int existing = files.isEmpty() ? -1 : playlistModel_->indexOf(files.first());
  const int first = existing >= 0 ? existing : added;
  if (first < 0) return;
  syncControlAvailability();
  if (playFirstAdded) {
    playPlaylistIndex(first, false);
    playlistPanel_->revealFile(playlistModel_->fileAt(first));
  } else {
    playlistPanel_->scrollToCurrent();
  }
}

void MainWindow::addToImageList(const QStringList& files, bool showFirstAdded) {
  const int added = imageModel_->addFiles(files, false, true);
  const int existing = files.isEmpty() ? -1 : imageModel_->indexOf(files.first());
  const int first = existing >= 0 ? existing : added;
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
  if (!showingImage_ && engine_.isReady()) {
    if (!showingStaticVideoPreview_ && activeVideoFrameGeneration_ != 0 &&
        pendingVlcSeekTimeMs_ < 0)
      resumePositions_[engine_.currentFile()] = std::max<qint64>(0, engine_.time());
    else
      activeVideoFrameGeneration_ = 0;
    engine_.pause();
  }
  pendingVlcSeekTimeMs_ = -1;
  showingImage_ = true;
  hideTimelinePreview();
  showingStaticVideoPreview_ = false;
  waitingForPlaybackFrame_ = false;
  invalidatePreview();
  playbackStarting_ = false;
  imageModel_->setCurrentIndex(index);
  if (switchingFromVideoList) activateList(true);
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
    playPlaylistIndex(playlistModel_->currentIndex(), false, true);
  } else {
    showEmptyMediaState();
  }
}

void MainWindow::showEmptyMediaState() {
  invalidatePreview();
  playbackStarting_ = false;
  activeVideoFrameGeneration_ = 0;
  vlcPlaybackStarted_ = false;
  pendingVlcSeekTimeMs_ = -1;
  engine_.close();
  yuvWidget_->clearFrame();
  showingImage_ = false;
  hideTimelinePreview();
  showingStaticVideoPreview_ = false;
  waitingForPlaybackFrame_ = false;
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

void MainWindow::playPlaylistIndex(int index, bool forcePlay, bool previewOnly) {
  if (index < 0 || index >= playlistModel_->rowCount()) return;
  const QString file = playlistModel_->fileAt(index);
  if (!QFileInfo::exists(file)) {
    removePlaylistItems({playlistModel_->index(index)});
    showRecordNotice(tr("Removed missing video: %1").arg(QFileInfo(file).fileName()));
    return;
  }
  if (playlistModel_->currentIndex() != index) {
    hideTimelinePreview();
    pendingVlcSeekTimeMs_ = -1;
  }
  showingImage_ = false;
  controlsHideTimer_->start();
  fadeControls(true);
  activateList(false);
  playlistModel_->setCurrentIndex(index);
  // Image → Video list switching should restore the existing paused player.
  // Its current frame and playback position are already retained by libVLC.
  if (previewOnly && vlcPlaybackStarted_ && engine_.isReady() &&
      activeVideoFrameGeneration_ == engine_.frameGeneration() &&
      selectedRenderMode() == engine_.renderMode() &&
      engine_.currentFile() == file) {
    showingStaticVideoPreview_ = false;
    waitingForPlaybackFrame_ = false;
    activeVideoFrameGeneration_ = engine_.frameGeneration();
    const auto mode = engine_.renderMode();
    videoStack_->setCurrentWidget(mode == VideoEngine::RenderMode::OpenGL
                                      ? static_cast<QWidget*>(yuvWidget_)
                                      : nativeWidget_);
    layoutControls();
    engine_.pause();
    setVideoTimeline(std::max<qint64>(0, engine_.time()),
                     std::max(playlistModel_->durationAt(index), engine_.duration()));
    setWindowTitle(tr("%1 — AsterViewX").arg(QFileInfo(file).fileName()));
    playlistPanel_->scrollToCurrent();
    return;
  }

  const bool shouldPlay = forcePlay || (!previewOnly && autoPlayCheck_->isChecked());
  if (!shouldPlay) {
    previewVideoIndex(index);
    return;
  }

  if (videoPreviewPath_ != file) {
    invalidatePreview();
    videoPreviewLoader_->request(file, resumePositions_.value(file), videoPreviewRequestId_);
  }
  showingStaticVideoPreview_ = true;
  waitingForPlaybackFrame_ = true;
  videoStack_->setCurrentWidget(videoPreviewWidget_);
  loadCurrent(-1, forcePlay, !previewOnly);
}

void MainWindow::previewVideoIndex(int index) {
  if (index < 0 || index >= playlistModel_->rowCount()) return;
  const QString file = playlistModel_->fileAt(index);
  if (!QFileInfo::exists(file)) {
    removePlaylistItems({playlistModel_->index(index)});
    showRecordNotice(tr("Removed missing video: %1").arg(QFileInfo(file).fileName()));
    return;
  }
  if (playlistModel_->currentIndex() != index) {
    hideTimelinePreview();
    pendingVlcSeekTimeMs_ = -1;
  }
  playbackStarting_ = false;
  pauseWhenPlaybackStarts_ = false;
  const bool useCurrentEngineTime = vlcPlaybackStarted_ &&
                                    activeVideoFrameGeneration_ == engine_.frameGeneration() &&
                                    engine_.currentFile() == file &&
                                    !showingStaticVideoPreview_;
  if (engine_.isReady() && engine_.isPlaying()) {
    resumePositions_[engine_.currentFile()] = engine_.time();
    engine_.pause();
  }
  if (useCurrentEngineTime) {
    showingImage_ = false;
    showingStaticVideoPreview_ = false;
    waitingForPlaybackFrame_ = false;
    activeVideoFrameGeneration_ = engine_.frameGeneration();
    activateList(false);
    playlistModel_->setCurrentIndex(index);
    const qint64 previewTime = std::max<qint64>(0, engine_.time());
    resumePositions_[file] = previewTime;
    setVideoTimeline(previewTime,
                     std::max(playlistModel_->durationAt(index), engine_.duration()));
    videoStack_->setCurrentWidget(engine_.renderMode() == VideoEngine::RenderMode::OpenGL
                                      ? static_cast<QWidget*>(yuvWidget_)
                                      : nativeWidget_);
    controlsHideTimer_->start();
    fadeControls(true);
    setWindowTitle(tr("%1 — AsterViewX").arg(QFileInfo(file).fileName()));
    return;
  }
  showingImage_ = false;
  showingStaticVideoPreview_ = true;
  waitingForPlaybackFrame_ = false;
  activeVideoFrameGeneration_ = 0;
  activateList(false);
  playlistModel_->setCurrentIndex(index);
  const qint64 previewTime = resumePositions_.value(file, 0);
  setVideoTimeline(previewTime, playlistModel_->durationAt(index));
  videoStack_->setCurrentWidget(videoPreviewWidget_);
  controlsHideTimer_->start();
  fadeControls(true);
  setWindowTitle(tr("%1 — AsterViewX").arg(QFileInfo(file).fileName()));
  if (videoPreviewPath_ != file || std::abs(previewTimeUs_ - previewTime * 1000) > 1000) {
    invalidatePreview();
    videoPreviewLoader_->request(file, previewTime, videoPreviewRequestId_);
  }
}

void MainWindow::setVideoTimeline(qint64 timeMs, qint64 durationMs) {
  durationMs = std::max<qint64>(0, durationMs);
  timeMs = std::clamp<qint64>(timeMs, 0, durationMs > 0 ? durationMs : timeMs);
  positionSlider_->setRange(0, static_cast<int>(std::min<qint64>(durationMs, INT_MAX)));
  positionSlider_->setValue(static_cast<int>(std::min<qint64>(timeMs, INT_MAX)));
  timeLabel_->setText(formattedTime(timeMs) + " / " + formattedTime(durationMs));
}

void MainWindow::showPausedVideoFrameAt(qint64 timeMs) {
  const int currentIndex = playlistModel_->currentIndex();
  if (currentIndex < 0 || showingImageList_) return;

  const QString file = playlistModel_->fileAt(currentIndex);
  const qint64 duration = std::max(
      playlistModel_->durationAt(currentIndex),
      engine_.currentFile() == file ? engine_.duration() : qint64{0});
  timeMs = std::clamp<qint64>(timeMs, 0, duration > 0 ? duration : timeMs);
  resumePositions_[file] = timeMs;
  setVideoTimeline(timeMs, duration);
  if (engine_.isPlaying() && engine_.currentFile() == file) engine_.pause();
  playbackStarting_ = false;
  pendingVlcSeekTimeMs_ = -1;
  showingStaticVideoPreview_ = true;
  waitingForPlaybackFrame_ = false;
  activeVideoFrameGeneration_ = 0;
  videoStack_->setCurrentWidget(videoPreviewWidget_);
  invalidatePreview();
  videoPreviewLoader_->request(file, timeMs, videoPreviewRequestId_);
}

void MainWindow::invalidatePreview() {
  ++videoPreviewRequestId_;
  previewTimeUs_ = -1;
  videoPreviewPath_.clear();
  videoPreviewWidget_->clearFrame();
  stepPending_ = false;
  extraSteps_ = 0;
}

void MainWindow::stepVideoFrame(bool backward) {
  const QString path = selectedVideoFile();
  if (path.isEmpty() || playbackStarting_) return;
  if (stepPending_) {
    extraSteps_ = std::clamp(extraSteps_ + (backward ? -1 : 1), -20, 20);
    return;
  }
  const bool exact = showingStaticVideoPreview_ && videoPreviewPath_ == path && previewTimeUs_ >= 0;
  const qint64 startUs = exact ? previewTimeUs_ : qint64(positionSlider_->value()) * 1000;
  if (engine_.isPlaying()) engine_.pause();
  pendingVlcSeekTimeMs_ = -1;
  waitingForPlaybackFrame_ = false;
  activeVideoFrameGeneration_ = 0;
  showingStaticVideoPreview_ = true;
  stepPending_ = true;
  videoPreviewLoader_->requestStep(path, startUs, backward ? -1 : 1, ++videoPreviewRequestId_);
  showControlsTemporarily();
}

void MainWindow::seekBy(qint64 milliseconds) {
  if (selectedVideoFile().isEmpty() || playbackStarting_) return;
  beginSeek();
  const qint64 maximum = std::max(0, positionSlider_->maximum() - 1);
  positionSlider_->setValue(static_cast<int>(std::clamp<qint64>(
      positionSlider_->value() + milliseconds, 0, maximum)));
  finishSeek();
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
  pendingTimelinePreviewTimeMs_ = sliderValueAt(positionSlider_, sliderX);
  timelinePreviewTime_->setText(formattedTime(pendingTimelinePreviewTimeMs_));

  positionTimelinePreview();
  timelinePreview_->show();
  timelinePreview_->raise();

  // Debounce decoding until the pointer briefly settles. Restarting the timer
  // is important: invalidating every in-flight request while the mouse moves
  // faster than FFmpeg can decode would leave the preview permanently blank.
  timelinePreviewTimer_->start();
}

void MainWindow::positionTimelinePreview() {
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
  if (timelinePreviewImage_) timelinePreviewImage_->clear();
  timelinePreview_->setFixedSize(200, 114);
  timelinePreviewImage_->setGeometry(1, 1, 198, 112);
  timelinePreviewTime_->setGeometry(68, 88, 64, 20);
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
  if (index < 0) return;
  if (showingStaticVideoPreview_ && vlcPlaybackStarted_ && engine_.isReady() &&
      engine_.currentFile() == selectedVideoFile() && selectedRenderMode() == engine_.renderMode()) {
    activeVideoFrameGeneration_ = engine_.frameGeneration();
    showingStaticVideoPreview_ = false;
    pendingVlcSeekTimeMs_ = positionSlider_->value();
    seekTimer_.restart();
    engine_.setTime(pendingVlcSeekTimeMs_);
    engine_.play();
    videoStack_->setCurrentWidget(selectedRenderMode() == VideoEngine::RenderMode::OpenGL
                                      ? static_cast<QWidget*>(yuvWidget_) : nativeWidget_);
    invalidatePreview();
  } else if (showingStaticVideoPreview_ ||
      engine_.currentFile() != playlistModel_->fileAt(index)) {
    playPlaylistIndex(index);
  } else {
    engine_.play();
  }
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
  if (showingImageList_) return -1;
  const int count = playlistPanel_->browseCount();
  if (count == 0) return -1;
  const int current = playlistPanel_->browsePosition(playlistModel_->currentIndex());
  if (current < 0) return playlistPanel_->sourceRowAt(forward ? 0 : count - 1);
  if (automatic && playMode_ == PlayMode::RepeatOne) return playlistModel_->currentIndex();
  if (playMode_ == PlayMode::Shuffle && count > 1) {
    int candidate = QRandomGenerator::global()->bounded(count - 1);
    if (candidate >= current) ++candidate;
    return playlistPanel_->sourceRowAt(candidate);
  }
  int candidate = current + (forward ? 1 : -1);
  if (automatic && playMode_ == PlayMode::Sequential && candidate >= count) return -1;
  return playlistPanel_->sourceRowAt((candidate + count) % count);
}

void MainWindow::handlePlaybackEnded() {
  if (showingImageList_ || (!waitingForPlaybackFrame_ && showingStaticVideoPreview_) ||
      engine_.currentFile() != selectedVideoFile()) return;
  const QString endedFile = engine_.currentFile();
  if (!endedFile.isEmpty()) resumePositions_[endedFile] = 0;
  const int next = adjacentIndex(true, true);
  if (next >= 0) {
    playPlaylistIndex(next);
  } else {
    stopPlayback();
  }
}

void MainWindow::removePlaylistItems(const QModelIndexList& indexes) {
  if (indexes.isEmpty()) return;
  const bool images = indexes.first().model() == imageModel_;
  PlaylistModel* model = images ? imageModel_ : playlistModel_;
  const int selected = model->currentIndex();
  QList<int> rows;
  bool removesPlaying = false;
  for (const QModelIndex& index : indexes) {
    if (!index.isValid() || index.model() != model || rows.contains(index.row())) continue;
    rows << index.row();
    removesPlaying |= !images && model->fileAt(index.row()) == engine_.currentFile();
  }
  if (rows.isEmpty()) return;

  // Choose the next visible entry before removing any rows. A proxy's
  // ordering can differ from the source model, even within the same folder.
  QPersistentModelIndex replacement;
  if (images == showingImageList_ && rows.contains(selected)) {
    const int position = playlistPanel_->browsePosition(selected);
    const int count = playlistPanel_->browseCount();
    for (int direction : {1, -1}) {
      for (int i = position + direction; i >= 0 && i < count; i += direction) {
        const int candidate = playlistPanel_->sourceRowAt(i);
        if (candidate < 0 || rows.contains(candidate)) continue;
        replacement = model->index(candidate);
        break;
      }
      if (replacement.isValid()) break;
    }
  }
  const bool playing = !images && engine_.isPlaying();
  std::sort(rows.begin(), rows.end(), std::greater<int>());
  for (int row : rows) model->removeRow(row);
  if (replacement.isValid()) model->setCurrentIndex(replacement.row());
  if (images) {
    syncImageView();
    return;
  }
  if (removesPlaying) {
    engine_.close();
    vlcPlaybackStarted_ = false;
    yuvWidget_->clearFrame();
  }
  if (rows.contains(selected) && !showingImageList_) {
    invalidatePreview();
    const int current = model->currentIndex();
    // Do not recursively remove every unavailable file on a disconnected
    // drive, or automatically play something outside the visible group.
    if (current < 0 || !QFileInfo(model->fileAt(current)).isFile()) {
      showEmptyMediaState();
    } else {
      const bool continuePlayback = playing && replacement.isValid();
      playPlaylistIndex(current, continuePlayback, !continuePlayback);
    }
  }
  syncControlAvailability();
}

void MainWindow::clearPlaylist() {
  if (playlistModel_->rowCount() == 0) return;
  playlistModel_->clear();
  resumePositions_.clear();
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
  const int panelWidth = playlistPanel_ && playlistPanel_->isVisible()
                             ? playlistPanel_->minimumWidth() +
                                   (playlistSeparator_ ? playlistSeparator_->width() : 0)
                             : 0;
  setMinimumWidth(collapsedMinimumWidth_ + panelWidth);
}

void MainWindow::togglePlayback() {
  if (showingImageList_ || stepPending_) return;
  if (playbackStarting_) {
    // libVLC reports itself as not playing while a slow decoder is opening.
    // Re-entering playCurrent() in that window would synchronously destroy
    // and recreate the player on the GUI thread. Remember the user's latest
    // intent and apply it when the first decoded frame arrives instead.
    pauseWhenPlaybackStarts_ = !pauseWhenPlaybackStarts_;
    playButton_->setIcon(QIcon(pauseWhenPlaybackStarts_
                                   ? ":/player-icons/play.svg"
                                   : ":/player-icons/pause.svg"));
    playButton_->setToolTip(pauseWhenPlaybackStarts_ ? tr("Play") : tr("Pause"));
    showControlsTemporarily();
    return;
  }
  if (showingStaticVideoPreview_ || !engine_.isReady()) {
    playCurrent();
  } else {
    engine_.togglePause();
  }
}

void MainWindow::stopPlayback() {
  playbackStarting_ = false;
  pauseWhenPlaybackStarts_ = false;
  if (showingStaticVideoPreview_ && engine_.currentFile() != selectedVideoFile()) {
    showPausedVideoFrameAt(0);
    return;
  }
  engine_.stop();
  waitingForPlaybackFrame_ = false;
  vlcPlaybackStarted_ = false;
  if (!selectedVideoFile().isEmpty()) showPausedVideoFrameAt(0);
  playButton_->setIcon(QIcon(":/player-icons/play.svg"));
  playButton_->setToolTip(tr("Play"));
  positionSlider_->setValue(0);
  yuvWidget_->clearFrame();
  showControlsTemporarily();
}

VideoEngine::RenderMode MainWindow::selectedRenderMode() const {
  return rendererCombo_->currentIndex() == 0 ? VideoEngine::RenderMode::OpenGL
                                             : VideoEngine::RenderMode::NativeWindow;
}

void MainWindow::loadCurrent(qint64 restoreTime, bool forcePlay, bool allowAutoPlay) {
  const int currentIndex = playlistModel_->currentIndex();
  if (currentIndex < 0 || currentIndex >= playlistModel_->rowCount()) return;
  const QString currentFile = playlistModel_->fileAt(currentIndex);
  const bool shouldStartPlayback =
      forcePlay || (allowAutoPlay && autoPlayCheck_->isChecked());
  showingImage_ = false;
  playbackStarting_ = shouldStartPlayback;
  pauseWhenPlaybackStarts_ = false;
  vlcPlaybackStarted_ = false;
  pendingVlcSeekTimeMs_ = -1;
  activeVideoFrameGeneration_ = 0;
  if (restoreTime < 0) restoreTime = resumePositions_.value(currentFile, 0);
  setVideoTimeline(restoreTime, playlistModel_->durationAt(currentIndex));
  const auto mode = selectedRenderMode();
  waitingForPlaybackFrame_ = true;
  showingStaticVideoPreview_ = true;
  videoStack_->setCurrentWidget(videoPreviewWidget_);
  yuvWidget_->clearFrame();
  layoutControls();
  const WId id = mode == VideoEngine::RenderMode::NativeWindow ? nativeWidget_->winId() : 0;
  if (!engine_.load(currentFile, mode, id)) {
    playbackStarting_ = false;
    return;
  }
  activeVideoFrameGeneration_ = engine_.frameGeneration();
  if (subtitles_.contains(currentFile) && !engine_.addSubtitle(subtitles_.value(currentFile)))
    showRecordNotice(tr("Could not load the selected subtitle."));
  engine_.setVolume(volumeSlider_->value());
  if (shouldStartPlayback) {
    engine_.playFrom(restoreTime);
    const quint64 generation = activeVideoFrameGeneration_;
    QTimer::singleShot(5000, this, [this, generation] {
      if (!playbackStarting_ || !waitingForPlaybackFrame_ ||
          generation != activeVideoFrameGeneration_ || generation != engine_.frameGeneration() ||
          engine_.currentFile() != selectedVideoFile()) return;
      // A decoder without a usable output can enter Playing without ever
      // delivering a frame. Keep the requested position and pause intent.
      if (engine_.renderMode() == VideoEngine::RenderMode::OpenGL) {
        rendererCombo_->setCurrentIndex(1);
        showRecordNotice(tr("No OpenGL frames received. Using VLC native video."));
      } else {
        const auto position = positionSlider_->value();
        engine_.close();
        showPausedVideoFrameAt(position);
        showRecordNotice(tr("No video output. Playback stopped."));
      }
    });
  } else {
    // A paused VLC player cannot reliably produce a frame when pause and
    // seek happen together. Decode the requested frame independently and
    // leave VLC completely idle until the user starts playback.
    videoPreviewPath_.clear();
    videoPreviewLoader_->request(currentFile, restoreTime, ++videoPreviewRequestId_);
  }
  setWindowTitle(tr("%1 — AsterViewX").arg(QFileInfo(currentFile).fileName()));
  playlistPanel_->scrollToCurrent();
}

void MainWindow::switchRenderer(int) {
  if (!restoringSettings_) scheduleSaveSettings();
  if (selectedVideoFile().isEmpty() || !engine_.isReady() ||
      selectedVideoFile() != engine_.currentFile() ||
      (showingStaticVideoPreview_ && !waitingForPlaybackFrame_)) return;
  const qint64 time = std::max<qint64>(0, positionSlider_->value());
  const bool resume = playbackStarting_ ? !pauseWhenPlaybackStarts_ : engine_.isPlaying();
  if (!resume) {
    showPausedVideoFrameAt(time);
    return;
  }
  invalidatePreview();
  loadCurrent(time, true, false);
}

void MainWindow::updatePosition(qint64 timeMs, qint64 durationMs, double) {
  const QString engineFile = engine_.currentFile();
  const int engineIndex = playlistModel_->indexOf(engineFile);
  if (engineIndex >= 0 && durationMs > 0)
    playlistModel_->setDuration(engineIndex, durationMs);
  const int currentIndex = playlistModel_->currentIndex();
  const bool engineMatchesSelection = currentIndex >= 0 &&
      playlistModel_->fileAt(currentIndex) == engineFile;
  if (pendingVlcSeekTimeMs_ >= 0 && engineMatchesSelection) {
    if (std::abs(timeMs - pendingVlcSeekTimeMs_) > 500 &&
        seekTimer_.isValid() && seekTimer_.elapsed() < 1500) return;
    pendingVlcSeekTimeMs_ = -1;
  }
  // While an FFmpeg-decoded seek frame is visible, VLC remains paused at its
  // previous decoder position. Its progress timer must not overwrite the
  // requested seek time used by the next play operation.
  if (showingImageList_ || !engineMatchesSelection || showingStaticVideoPreview_ ||
      activeVideoFrameGeneration_ == 0) return;
  if (!engineFile.isEmpty()) resumePositions_[engineFile] = timeMs;
  if (!seeking_) {
    positionSlider_->setRange(0, static_cast<int>(std::min<qint64>(durationMs, INT_MAX)));
    positionSlider_->setValue(static_cast<int>(std::min<qint64>(timeMs, INT_MAX)));
  }
  timeLabel_->setText(formattedTime(timeMs) + " / " + formattedTime(durationMs));
}

void MainWindow::updateState(int state) {
  if (state == libvlc_Playing) {
    // Playback can finish opening after the user has already previewed
    // another file. Suppress the late start and leave its preview untouched.
    if (showingImageList_ || (showingStaticVideoPreview_ && !waitingForPlaybackFrame_) ||
        engine_.currentFile() != selectedVideoFile()) {
      engine_.pause();
      return;
    }
    const bool pendingPause = playbackStarting_ && pauseWhenPlaybackStarts_;
    playButton_->setIcon(QIcon(pendingPause ? ":/player-icons/play.svg"
                                           : ":/player-icons/pause.svg"));
    playButton_->setToolTip(pendingPause ? tr("Play") : tr("Pause"));
    showControlsTemporarily();
  } else if (state == libvlc_Paused || state == libvlc_Stopped || state == libvlc_Ended) {
    playButton_->setIcon(QIcon(":/player-icons/play.svg"));
    playButton_->setToolTip(tr("Play"));
    showControlsTemporarily();
  } else if (state == libvlc_Error) {
    playButton_->setIcon(QIcon(":/player-icons/play.svg"));
    playButton_->setToolTip(tr("Play"));
  }
}

void MainWindow::beginSeek() {
  seeking_ = true;
  resumeAfterSeek_ = engine_.isPlaying() && !showingStaticVideoPreview_;
}

void MainWindow::finishSeek() {
  if (!seeking_) return;
  const qint64 targetTime = positionSlider_->value();
  seeking_ = false;
  const int currentIndex = playlistModel_->currentIndex();
  if (currentIndex < 0 || showingImageList_) return;
  const QString file = playlistModel_->fileAt(currentIndex);
  resumePositions_[file] = targetTime;
  timeLabel_->setText(formattedTime(targetTime) + " / " +
                      formattedTime(playlistModel_->durationAt(currentIndex)));
  if (resumeAfterSeek_ && engine_.isReady() && engine_.currentFile() == file) {
    // Seeking an actively playing stream does not require a pause/play cycle.
    // Keeping VLC in Playing state avoids flickering the toolbar icon and lets
    // decoding continue directly from the requested timestamp.
    seekTimer_.restart();
    pendingVlcSeekTimeMs_ = targetTime;
    engine_.setTime(targetTime);
    resumePositions_[file] = targetTime;
  } else {
    showPausedVideoFrameAt(targetTime);
  }
  resumeAfterSeek_ = false;
}

void MainWindow::updateVolume(int value) {
  engine_.setVolume(value);
  muteButton_->setIcon(QIcon(value == 0 ? ":/player-icons/volume-off.svg"
                                        : ":/player-icons/volume.svg"));
  muteButton_->setToolTip(value == 0 ? tr("Unmute") : tr("Mute"));
  if (!restoringSettings_ && isVisible()) showVolumeNotice(value);
}

QString MainWindow::selectedVideoFile() const {
  if (showingImageList_ || !playlistModel_) return {};
  return playlistModel_->fileAt(playlistModel_->currentIndex());
}

bool MainWindow::canCaptureVideoFrame() const {
  const QString path = selectedVideoFile();
  if (path.isEmpty() || stepPending_ || pendingVlcSeekTimeMs_ >= 0) return false;
  if (showingStaticVideoPreview_)
    return videoPreviewPath_ == path && !videoPreviewWidget_->image().isNull();
  if (!vlcPlaybackStarted_ || engine_.currentFile() != path) return false;
  if (engine_.renderMode() == VideoEngine::RenderMode::NativeWindow) return true;
  const auto frame = yuvWidget_->currentFrame();
  return frame && frame->generation == activeVideoFrameGeneration_;
}

QImage MainWindow::currentVideoFrame() const {
  if (!canCaptureVideoFrame()) return {};
  if (showingStaticVideoPreview_) return videoPreviewWidget_->image();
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
      MediaFiles::imageFilter(), &filter);
  if (destination.isEmpty()) return;
  destination = MediaFiles::imageDestination(destination, filter);
  const QString error = MediaFiles::writeImage(frame, destination, original);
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
  const QString error = MediaFiles::copyOriginal(source, destination);
  if (!error.isEmpty()) QMessageBox::warning(this, tr("Save video"), error);
}

void MainWindow::openWithSystemPlayer() {
  const QString source = selectedVideoFile();
  if (!source.isEmpty() && !QDesktopServices::openUrl(QUrl::fromLocalFile(source)))
    showRecordNotice(tr("Unable to open with the system player"));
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

void MainWindow::addPlaybackMenus(QMenu& menu) {
  auto* speed = menu.addMenu(tr("Playback speed · %1×").arg(engine_.playbackRate()));
  for (float rate : {0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f}) {
    auto* action = speed->addAction(tr("%1×").arg(rate));
    action->setCheckable(true);
    action->setChecked(qFuzzyCompare(rate, engine_.playbackRate()));
    connect(action, &QAction::triggered, this, [this, rate] {
      if (!engine_.setPlaybackRate(rate)) return showRecordNotice(tr("Speed unavailable"));
      showRecordNotice(tr("Playback speed · %1×").arg(rate));
      scheduleSaveSettings();
    });
  }
  const QString media = selectedVideoFile();
  auto* seek = menu.addMenu(tr("Jump"));
  seek->setEnabled(!media.isEmpty());
  seek->addAction(tr("Back 10 seconds\tShift+←"), this, [this] { seekBy(-10000); });
  seek->addAction(tr("Forward 10 seconds\tShift+→"), this, [this] { seekBy(10000); });
  using TrackType = VideoEngine::TrackType;
  for (const auto type : {TrackType::Audio, TrackType::Subtitle}) {
    const bool subtitles = type == TrackType::Subtitle;
    QMenu* tracks = menu.addMenu(subtitles ? tr("Subtitles") : tr("Audio track"));
    tracks->setEnabled(!media.isEmpty());
    if (!media.isEmpty() && media == engine_.currentFile()) {
      const int selected = engine_.selectedTrack(type);
      for (const auto& track : engine_.tracks(type)) {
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
    if (tracks->isEmpty()) tracks->addAction(tr("No tracks loaded"))->setEnabled(false);
    if (subtitles) {
      tracks->addSeparator();
      tracks->addAction(tr("Load subtitle file…"), this, [this, media] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Load subtitle"),
            QFileInfo(media).absolutePath(), tr("Subtitles (*.srt *.ass *.ssa *.vtt *.sub *.idx)"));
        if (media == selectedVideoFile()) loadSubtitle(path);
      });
    }
  }
}

void MainWindow::recordScreenArea() {
  if (screenRecorder_.isActive()) {
    stopScreenRecording();
    return;
  }
  QString error;
  if (!screenRecorder_.requestScreenRecordingPermission(&error)) {
    QMessageBox::warning(this, tr("Screen recording"), error);
    return;
  }
  if (screenSelectionOverlay_ || screenshotStarting_) return;
  auto* dialog = new ScreenRecordSetupDialog(this);
  connect(dialog, &ScreenRecordSetupDialog::recordingConfigured, this,
          [this](const ScreenRecordOptions& options) {
            createScreenSelectionOverlay();
            screenSelectionOverlay_->begin(options);
          });
  dialog->exec();
  dialog->deleteLater();
}

void MainWindow::configureScreenshotShortcut() {
  QDialog popup(this);
  popup.setWindowTitle(tr("截图快捷键"));
  auto* layout = new QVBoxLayout(&popup);
  auto* hint = new QLabel(tr("使用 Ctrl、Alt 或系统键搭配字母、数字或 F1 至 F12"), &popup);
  auto* editor = new QKeySequenceEdit(screenshotShortcut_->key(), &popup);
  auto* global = new QCheckBox(tr("其他应用在前台时也可使用"), &popup);
  global->setChecked(!globalScreenshot_->sequence().isEmpty());
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &popup);
  layout->addWidget(hint);
  layout->addWidget(editor);
  layout->addWidget(global);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &popup, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &popup, [&] {
    const QKeySequence sequence = editor->keySequence();
    if (!GlobalShortcut::supported(sequence) || sequence == QKeySequence(QKeySequence::Find) ||
        sequence == QKeySequence(QKeySequence::Open)) {
      QMessageBox::information(&popup, tr("截图快捷键"), tr("此组合无效或已分配给应用内功能。"));
      return;
    }
    if (!globalScreenshot_->setSequence(global->isChecked() ? sequence : QKeySequence())) {
      QMessageBox::information(&popup, tr("截图快捷键"), tr("系统无法注册该快捷键。请更换组合或取消全局选项。"));
      return;
    }
    screenshotShortcut_->setKey(sequence);
    screenshotShortcut_->setEnabled(!global->isChecked());
    QSettings settings;
    settings.setValue("screenshot/key", sequence.toString(QKeySequence::PortableText));
    settings.setValue("screenshot/global", global->isChecked());
    popup.accept();
  });
  popup.exec();
}

void MainWindow::takeScreenShot() {
  if (QApplication::activeModalWidget()) return;
  if (screenSelectionOverlay_ || screenshotStarting_ || screenRecorder_.isActive()) return;
#ifdef Q_OS_MACOS
  QString error;
  if (!screenRecorder_.requestScreenRecordingPermission(&error)) {
    QMessageBox::warning(this, tr("Screenshot"), error);
    return;
  }
#endif

  // Hide the player and its context menu before grabbing the desktop.
  restoreWindowAfterScreenshot_ = isVisible();
  screenshotWasFullScreen_ = isFullScreen();
  screenshotStarting_ = true;
  if (restoreWindowAfterScreenshot_) hide();
  QTimer::singleShot(200, this, [this] {
    screenshotStarting_ = false;
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    const auto source = screen ? screen->grabWindow(0) : QPixmap();
    if (source.isNull()) {
      if (restoreWindowAfterScreenshot_) {
        screenshotWasFullScreen_ ? showFullScreen() : showNormal();
        raise(); activateWindow();
      }
      restoreWindowAfterScreenshot_ = false;
      screenshotWasFullScreen_ = false;
      QMessageBox::warning(this, tr("Screenshot"), tr("Unable to capture the selected screen."));
      return;
    }
    createScreenSelectionOverlay();
    screenSelectionOverlay_->beginScreenshot(screen, source.toImage());
  });
}

void MainWindow::startScreenRecording(QScreen* screen, const QRect& screenRect,
                                      const ScreenRecordOptions& options) {
  const bool gif = options.format == ScreenRecordOptions::Format::Gif;
  // GIF recordings belong to the image library and are therefore stored with
  // screenshots; MP4 recordings remain in the recordings directory.
  const QString outputDirectory = options.outputDirectory.isEmpty()
      ? (gif ? screenshotDirectory() : recordingDirectory()) : options.outputDirectory;
  if (!QDir().mkpath(outputDirectory)) {
    QMessageBox::warning(this, tr("Screen recording"),
                         tr("Unable to create the recordings folder."));
    destroyScreenSelectionOverlay();
    return;
  }
  const QStorageInfo storage(outputDirectory);
  constexpr qint64 kMinimumFreeBytes = 512LL * 1024 * 1024;
  if (!storage.isValid() || storage.bytesAvailable() < kMinimumFreeBytes) {
    QMessageBox::warning(this, tr("Screen recording"),
                         tr("At least 512 MB of free disk space is required to start recording."));
    destroyScreenSelectionOverlay();
    return;
  }
  const QString output = QDir(outputDirectory).filePath(
      "AsterViewX Recording " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss-zzz") +
      (gif ? ".gif" : ".mp4"));
  // The platform excludes or hides both of our windows. Keep the exact
  // selected pixels and let the encoder align the outer edges to even sizes.
  const QRect captureRect = screenRect;
  screenSelectionOverlay_->setStarting(true);
  recordingWasFullScreen_ = isFullScreen();
  restoreWindowAfterRecording_ = options.hideMainWindow && isVisible();
  if (restoreWindowAfterRecording_) hide();
  if (!screenRecorder_.start(screen, captureRect, output, options, screenSelectionOverlay_->winId(),
                             screenSelectionOverlay_->toolbarId())) {
    restoreRecordingControls();
    QMessageBox::warning(this, tr("Screen recording"), tr("Unable to start screen recording."));
  }
}

void MainWindow::stopScreenRecording() {
  if (!screenRecorder_.isActive()) return;
  destroyScreenSelectionOverlay();
  homeRecordButton_->setEnabled(false);
  recordButton_->setEnabled(false);
  screenRecorder_.stop();
}

void MainWindow::restoreRecordingControls() {
  destroyScreenSelectionOverlay();
  homeRecordButton_->setEnabled(true);
  homeRecordButton_->setText(tr("录屏"));
  recordButton_->setEnabled(true);
  recordButton_->setIcon(QIcon(":/player-icons/record.svg"));
  recordButton_->setToolTip(tr("Record screen"));
  if (restoreWindowAfterRecording_) {
    recordingWasFullScreen_ ? showFullScreen() : showNormal();
    raise();
    activateWindow();
    restoreWindowAfterRecording_ = false;
  }
  if (closeWhenSaved_) QTimer::singleShot(0, this, &QWidget::close);
}

void MainWindow::createScreenSelectionOverlay() {
  destroyScreenSelectionOverlay();
  // Keep this top-level mask independent: hiding the main window must not hide
  // its owned tool windows while a selection recording is active.
  screenSelectionOverlay_ = new ScreenSelectionOverlay(nullptr);
  connect(screenSelectionOverlay_, &ScreenSelectionOverlay::recordingRequested, this,
          &MainWindow::startScreenRecording);
  connect(screenSelectionOverlay_, &ScreenSelectionOverlay::pauseRequested,
          &screenRecorder_, &ScreenRecorderService::setPaused);
  connect(screenSelectionOverlay_, &ScreenSelectionOverlay::stopRequested, this,
          &MainWindow::stopScreenRecording);
  connect(screenSelectionOverlay_, &ScreenSelectionOverlay::screenshotRequested, this,
          &MainWindow::handleScreenShot);
  connect(screenSelectionOverlay_, &ScreenSelectionOverlay::cancelled, this, [this] {
    destroyScreenSelectionOverlay();
    if (screenRecorder_.isActive()) screenRecorder_.stop();
    if (restoreWindowAfterScreenshot_) {
      screenshotWasFullScreen_ ? showFullScreen() : showNormal();
      raise(); activateWindow();
    }
    restoreWindowAfterScreenshot_ = false;
    screenshotWasFullScreen_ = false;
    screenshotStarting_ = false;
  });
}

void MainWindow::destroyScreenSelectionOverlay() {
  if (!screenSelectionOverlay_) return;
  screenSelectionOverlay_->hide();
  screenSelectionOverlay_->deleteLater();
  screenSelectionOverlay_ = nullptr;
}

void MainWindow::handleScreenShot(const QImage& shot) {
  if (shot.isNull()) return;
  const QString directory = screenshotDirectory();
  if (!QDir().mkpath(directory)) {
    QMessageBox::warning(this, tr("Screenshot"),
                         tr("Unable to create the screenshot folder."));
    return;
  }
  const QString path = QDir(directory).filePath(
      QStringLiteral("AsterViewX Screenshot %1.png")
          .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss-zzz")));
  const QString error = MediaFiles::writeImage(shot, path);
  if (!error.isEmpty()) {
    QMessageBox::warning(this, tr("Screenshot"), error);
    return;
  }
  QApplication::clipboard()->setImage(shot);
  imageModel_->prependFiles({path}, false, true);
  showRecordNotice(tr("Screenshot saved and copied to clipboard"));
  destroyScreenSelectionOverlay();
  if (restoreWindowAfterScreenshot_) {
    screenshotWasFullScreen_ ? showFullScreen() : showNormal();
    raise(); activateWindow();
  }
  restoreWindowAfterScreenshot_ = false;
  screenshotWasFullScreen_ = false;
  screenshotStarting_ = false;
}

void MainWindow::loadSavedScreenshots() {
  const QDir directory(screenshotDirectory());
  if (!directory.exists()) return;
  const QFileInfoList files = directory.entryInfoList(
      {QStringLiteral("*.png"), QStringLiteral("*.gif")}, QDir::Files | QDir::Readable,
      QDir::Time | QDir::Reversed);
  QStringList paths;
  for (const QFileInfo& file : files) paths << file.absoluteFilePath();
  imageModel_->prependFiles(paths, false, true);
}

void MainWindow::loadSavedRecordings() {
  for (const QString& location : captureDirectories_) {
    const QDir saved(location);
    if (!saved.exists()) continue;
    QStringList videos, images;
    for (const auto& file : saved.entryInfoList({"AsterViewX Recording *.mp4", "AsterViewX Recording *.gif"},
                                                QDir::Files | QDir::Readable, QDir::Time)) {
      if (PlaylistModel::isSupportedImage(file.fileName())) images << file.absoluteFilePath();
      else videos << file.absoluteFilePath();
    }
    playlistModel_->addFiles(videos);
    imageModel_->prependFiles(images, false, true);
  }
  const QDir directory(recordingDirectory());
  if (!directory.exists()) return;
  const QFileInfoList files = directory.entryInfoList(
      {QStringLiteral("*.mp4")}, QDir::Files | QDir::Readable,
      QDir::Time | QDir::Reversed);
  QStringList paths;
  for (const QFileInfo& file : files) paths << file.absoluteFilePath();
  playlistModel_->addFiles(paths);
}

void MainWindow::showRecordNotice(const QString& text) {
  recordNotice_->setText(text);
  recordNotice_->adjustSize();
  recordNotice_->show();
  layoutNotices();
  recordNoticeTimer_->start();
}

void MainWindow::showVolumeNotice(int value) {
  volumeNotice_->setText(tr("Volume: %1%").arg(value));
  volumeNotice_->adjustSize();
  volumeNotice_->show();
  layoutNotices();
  volumeNoticeTimer_->start();
}

void MainWindow::showVideoMenu(const QPoint& position) {
  QWidget* source = qobject_cast<QWidget*>(sender());
  showVideoMenuAtGlobal((source ? source : videoStack_)->mapToGlobal(position));
}

void MainWindow::showVideoMenuAtGlobal(const QPoint& globalPosition) {
  QMenu menu(this);
  const bool hasVideo = !selectedVideoFile().isEmpty();
  if (hasVideo) {
    menu.addAction(tr("Play / Pause\tSpace"), this, &MainWindow::togglePlayback);
    menu.addAction(tr("Previous frame\tD"), this, [this] { stepVideoFrame(true); });
    menu.addAction(tr("Next frame\tF"), this, [this] { stepVideoFrame(false); });
    menu.addAction(tr("Stop"), this, &MainWindow::stopPlayback);
    addPlaybackMenus(menu);
  }
  const bool hasFrame = canCaptureVideoFrame();
  menu.addSeparator();
  menu.addAction(tr("Open media…\t%1").arg(QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText)), this, &MainWindow::openFiles);
  menu.addAction(tr("Open folder…"), this, &MainWindow::addFolder);
  menu.addAction(tr("Media list"), this, &MainWindow::togglePlaylistPanel);
  menu.addAction(tr("Capture to clipboard"), this, &MainWindow::takeSnapshotToClipboard)->setEnabled(hasFrame);
  menu.addAction(tr("Save snapshot…"), this, &MainWindow::saveSnapshot)->setEnabled(hasFrame);
  menu.addSeparator();
  QAction* recordAction = menu.addAction(screenRecorder_.isActive()
                                             ? tr("Stop screen recording")
                                             : tr("Record screen area…"));
  connect(recordAction, &QAction::triggered, this, &MainWindow::recordScreenArea);
  menu.addAction(tr("Take screenshot\t%1").arg(screenshotShortcut_->key().toString(QKeySequence::NativeText)),
                 this, &MainWindow::takeScreenShot);
  menu.addAction(tr("Screenshot shortcut…"), this, &MainWindow::configureScreenshotShortcut);
  menu.addAction(tr("Copy video file"), this, &MainWindow::copyCurrentFile)->setEnabled(hasVideo);
  menu.addAction(tr("Save video as…"), this, &MainWindow::saveCurrentFileAs)->setEnabled(hasVideo);
  menu.addAction(tr("Open with system player"), this, &MainWindow::openWithSystemPlayer)->setEnabled(hasVideo);
  menu.addSeparator();
  QMenu* rendererMenu = menu.addMenu(tr("Video renderer"));
  QAction* openGlAction = rendererMenu->addAction(tr("OpenGL YUV"));
  QAction* nativeAction = rendererMenu->addAction(tr("VLC native"));
  openGlAction->setCheckable(true);
  openGlAction->setEnabled(openGlAvailable_);
  nativeAction->setCheckable(true);
  openGlAction->setChecked(rendererCombo_->currentIndex() == 0);
  nativeAction->setChecked(rendererCombo_->currentIndex() == 1);
  connect(openGlAction, &QAction::triggered, this,
          [this] { rendererCombo_->setCurrentIndex(0); });
  connect(nativeAction, &QAction::triggered, this,
          [this] { rendererCombo_->setCurrentIndex(1); });
  QAction* autoPlayAction = menu.addAction(tr("Auto play"));
  autoPlayAction->setCheckable(true);
  autoPlayAction->setChecked(autoPlayCheck_->isChecked());
  connect(autoPlayAction, &QAction::toggled, autoPlayCheck_, &QCheckBox::setChecked);
  QAction* fpsAction = menu.addAction(tr("Show FPS"));
  fpsAction->setCheckable(true);
  fpsAction->setChecked(showFps_);
  connect(fpsAction, &QAction::toggled, this, [this](bool visible) {
    showFps_ = visible;
    updateFpsVisibility();
    scheduleSaveSettings();
  });
  QAction* videoInfoAction = menu.addAction(tr("Show video information"));
  videoInfoAction->setCheckable(true);
  videoInfoAction->setChecked(showVideoInfo_);
  connect(videoInfoAction, &QAction::toggled, this, [this](bool visible) {
    showVideoInfo_ = visible;
    updateVideoInfoVisibility();
    scheduleSaveSettings();
  });
  menu.addAction(isFullScreen() ? tr("Exit full screen") : tr("Full screen"),
                 this, &MainWindow::toggleFullScreen);
  menu.exec(globalPosition);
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

  if (positionSlider_->isSliderDown() || volumeSlider_->isSliderDown() ||
      controlsRect.contains(cursor)) {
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
  constexpr int kSideMargin = 24;
  constexpr int kBottomMargin = 18;
  const int controlsWidth = std::max(320, videoStack_->width() - 2 * kSideMargin);
  controls_->setGeometry((videoStack_->width() - controlsWidth) / 2,
                         std::max(0, videoStack_->height() - 58 - kBottomMargin),
                         controlsWidth, 58);
  controls_->raise();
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
      tr("File size: %1").arg(formattedFileSize(file.size()))};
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
      lines << tr("Duration: %1").arg(formattedTime(info.durationMs));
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
  const bool hasMultipleMedia = playlistPanel_ && !showingImageList_ &&
      (playlistPanel_->browseCount() > 1 || (playlistPanel_->browseCount() == 1 &&
       playlistPanel_->browsePosition(playlistModel_->currentIndex()) < 0));
  previousMediaButton_->setEnabled(hasMultipleMedia);
  playButton_->setEnabled(hasMedia || hasPlaylistItem);
  nextMediaButton_->setEnabled(hasMultipleMedia);
  muteButton_->setEnabled(hasSelectedVideo || hasMedia);
  positionSlider_->setEnabled(hasSelectedVideo || hasMedia);
  volumeSlider_->setEnabled(hasSelectedVideo || hasMedia);
}

void MainWindow::restoreSettings() {
  restoringSettings_ = true;
  QSettings settings;
  QVector<PlaylistModel::Item> items;
  const int count = settings.beginReadArray(QStringLiteral("playlist/items"));
  items.reserve(count);
  for (int i = 0; i < count; ++i) {
    settings.setArrayIndex(i);
    const QString path = settings.value(QStringLiteral("path")).toString();
    if (!path.isEmpty() && PlaylistModel::isSupportedVideo(path)) {
      items.push_back({path,
                       settings.value(QStringLiteral("duration"), 0).toLongLong(),
                       settings.value(QStringLiteral("favorite"), false).toBool()});
    }
  }
  settings.endArray();
  playlistModel_->setItems(items);
  playlistModel_->setCurrentIndex(settings.value(QStringLiteral("playlist/currentIndex"),
                                                  items.isEmpty() ? -1 : 0).toInt());
  if (!items.isEmpty()) requestVideoDurations({}, 0, items.size() - 1);
  playMode_ = static_cast<PlayMode>(std::clamp(
      settings.value(QStringLiteral("playlist/playMode"), 0).toInt(), 0, 3));
  playlistPanel_->setPlayMode(static_cast<int>(playMode_));
  QVector<PlaylistModel::Item> imageItems;
  const int imageCount = settings.beginReadArray(QStringLiteral("images/items"));
  imageItems.reserve(imageCount);
  for (int i = 0; i < imageCount; ++i) {
    settings.setArrayIndex(i);
    const QString path = settings.value(QStringLiteral("path")).toString();
    if (!path.isEmpty() && PlaylistModel::isSupportedImage(path)) {
      imageItems.push_back(
          {path, 0, settings.value(QStringLiteral("favorite"), false).toBool()});
    }
  }
  settings.endArray();
  imageModel_->setItems(imageItems);
  imageModel_->setCurrentIndex(settings.value(QStringLiteral("images/currentIndex"),
                                               imageItems.isEmpty() ? -1 : 0).toInt());
  activateList(settings.value(QStringLiteral("mediaList/imagesActive"), false).toBool());
  showEmptyMediaState();
  const bool restoreImage = settings.value(QStringLiteral("media/currentIsImage"), false).toBool();
  const bool playlistVisible =
      settings.value(QStringLiteral("playlist/visible"), false).toBool();
  playlistPanel_->setVisible(playlistVisible);
  playlistSeparator_->setVisible(playlistVisible);
  if (playlistPanel_->isVisible()) playlistPanel_->refreshThumbnails();
  updatePlaylistPanelMinimumWidth();
  volumeSlider_->setValue(std::clamp(
      settings.value(QStringLiteral("player/volume"), 90).toInt(), 0, 100));
  autoPlayCheck_->setChecked(settings.value(QStringLiteral("player/autoPlay"), true).toBool());
  engine_.setPlaybackRate(settings.value("player/rate", 1.0).toFloat());
  rendererCombo_->setCurrentIndex(settings.value("player/nativeRenderer", false).toBool() ? 1 : 0);
  showFps_ = settings.value(QStringLiteral("player/showFps"), true).toBool();
  showVideoInfo_ =
      settings.value(QStringLiteral("player/showVideoInfo"), false).toBool();
  updateFpsVisibility();
  updateVideoInfoVisibility();

  const int resumeCount = settings.beginReadArray(QStringLiteral("playlist/resumePositions"));
  for (int i = 0; i < resumeCount; ++i) {
    settings.setArrayIndex(i);
    const QString path = settings.value(QStringLiteral("path")).toString();
    if (!path.isEmpty()) resumePositions_[path] = settings.value(QStringLiteral("time"), 0).toLongLong();
  }
  settings.endArray();
  restoringSettings_ = false;
  syncControlAvailability();
  QTimer::singleShot(0, this, &MainWindow::layoutControls);
  // Restore the last visible media without starting playback automatically.
  // Wait until the main window and stacked image viewport have their final
  // size; fitting before this point computes from a near-zero viewport.
  QTimer::singleShot(50, this, [this, restoreImage] {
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
  QSettings settings;
  settings.beginWriteArray(QStringLiteral("playlist/items"));
  const QVector<PlaylistModel::Item> items = playlistModel_->items();
  for (int i = 0; i < items.size(); ++i) {
    settings.setArrayIndex(i);
    settings.setValue(QStringLiteral("path"), items[i].filePath);
    settings.setValue(QStringLiteral("duration"), items[i].durationMs);
    settings.setValue(QStringLiteral("favorite"), items[i].favorite);
  }
  settings.endArray();
  settings.beginWriteArray(QStringLiteral("images/items"));
  const QVector<PlaylistModel::Item> imageItems = imageModel_->items();
  for (int i = 0; i < imageItems.size(); ++i) {
    settings.setArrayIndex(i);
    settings.setValue(QStringLiteral("path"), imageItems[i].filePath);
    settings.setValue(QStringLiteral("favorite"), imageItems[i].favorite);
  }
  settings.endArray();
  settings.setValue(QStringLiteral("images/currentIndex"), imageModel_->currentIndex());
  settings.setValue(QStringLiteral("mediaList/imagesActive"), showingImageList_);
  settings.setValue(QStringLiteral("media/currentIsImage"), showingImage_);
  settings.setValue(QStringLiteral("playlist/currentIndex"), playlistModel_->currentIndex());
  settings.setValue(QStringLiteral("playlist/playMode"), static_cast<int>(playMode_));
  settings.setValue(QStringLiteral("playlist/visible"), playlistPanel_->isVisible());
  settings.setValue(QStringLiteral("player/volume"), volumeSlider_->value());
  settings.setValue(QStringLiteral("player/autoPlay"), autoPlayCheck_->isChecked());
  settings.setValue("player/rate", engine_.playbackRate());
  settings.setValue("player/nativeRenderer", rendererCombo_->currentIndex() == 1);
  settings.setValue(QStringLiteral("player/showFps"), showFps_);
  settings.setValue(QStringLiteral("player/showVideoInfo"), showVideoInfo_);

  settings.beginWriteArray(QStringLiteral("playlist/resumePositions"));
  int index = 0;
  for (auto iterator = resumePositions_.cbegin(); iterator != resumePositions_.cend(); ++iterator) {
    settings.setArrayIndex(index++);
    settings.setValue(QStringLiteral("path"), iterator.key());
    settings.setValue(QStringLiteral("time"), iterator.value());
  }
  settings.endArray();
  settings.sync();
}

void MainWindow::scheduleSaveSettings() {
  if (!settingsSaveTimer_) {
    saveSettings();
    return;
  }
  settingsSaveTimer_->start();
}

QString MainWindow::formattedTime(qint64 milliseconds) const {
  const qint64 seconds = std::max<qint64>(0, milliseconds) / 1000;
  const qint64 hours = seconds / 3600;
  const qint64 minutes = (seconds % 3600) / 60;
  const qint64 remainder = seconds % 60;
  return hours > 0
      ? QString("%1:%2:%3").arg(hours, 2, 10, QLatin1Char('0'))
            .arg(minutes, 2, 10, QLatin1Char('0')).arg(remainder, 2, 10, QLatin1Char('0'))
      : QString("%1:%2").arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(remainder, 2, 10, QLatin1Char('0'));
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (screenRecorder_.isActive()) {
    closeWhenSaved_ = true;
    stopScreenRecording();
    event->ignore();
    return;
  }
  destroyScreenSelectionOverlay();
  for (FolderScanner* scanner : folderScanners_) scanner->requestInterruption();
  for (FolderScanner* scanner : folderScanners_) scanner->wait();
  folderScanners_.clear();
  saveSettings();
  engine_.close();
  CommonWindow::closeEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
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
    case Qt::Key_Left: previousMedia(); return;
    case Qt::Key_Right: nextMedia(); return;
    case Qt::Key_F10: engine_.toggleMute(); volumeSlider_->setValue(engine_.volume()); return;
    case Qt::Key_F11: volumeSlider_->setValue(std::max(0, volumeSlider_->value() - 10)); return;
    case Qt::Key_F12: volumeSlider_->setValue(std::min(100, volumeSlider_->value() + 10)); return;
    case Qt::Key_Escape:
      if (isFullScreen()) { toggleFullScreen(); return; }
      break;
    default: break;
  }
  CommonWindow::keyPressEvent(event);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
  auto* eventWidget = qobject_cast<QWidget*>(watched);
  const bool eventInsideWindow = eventWidget && eventWidget->window() == this;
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

  if (watched == positionSlider_) {
    if (event->type() == QEvent::MouseMove) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      updateTimelinePreview(static_cast<int>(mouse->position().x()));
#else
      updateTimelinePreview(mouse->pos().x());
#endif
    } else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide) {
      hideTimelinePreview();
    }
  }

  if ((watched == positionSlider_ || watched == volumeSlider_) &&
      !static_cast<QWidget*>(watched)->isEnabled()) {
    switch (event->type()) {
      case QEvent::MouseButtonPress:
      case QEvent::MouseButtonRelease:
      case QEvent::MouseMove:
      case QEvent::Wheel:
      case QEvent::KeyPress:
      case QEvent::KeyRelease:
        return true;
      default:
        break;
    }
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

  if (watched == positionSlider_) {
    if (event->type() == QEvent::MouseButtonPress) {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() != Qt::LeftButton || positionSlider_->maximum() <= 0)
        return QWidget::eventFilter(watched, event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      const int x = static_cast<int>(mouse->position().x());
#else
      const int x = mouse->pos().x();
#endif
      positionSlider_->setValue(sliderValueAt(positionSlider_, x));
      positionSlider_->setSliderDown(true);
      updateTimelinePreview(x);
      return true;
    }
    if (event->type() == QEvent::MouseMove && positionSlider_->isSliderDown()) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      const int x = static_cast<int>(mouse->position().x());
#else
      const int x = mouse->pos().x();
#endif
      positionSlider_->setValue(sliderValueAt(positionSlider_, x));
      updateTimelinePreview(x);
      return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && positionSlider_->isSliderDown()) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() != Qt::LeftButton) return true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      const int x = static_cast<int>(mouse->position().x());
#else
      const int x = mouse->pos().x();
#endif
      positionSlider_->setValue(sliderValueAt(positionSlider_, x));
      positionSlider_->setSliderDown(false);
      return true;
    }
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
