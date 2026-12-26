#include "ScreenRecordSetupDialog.h"
#include "ScreenRecordRadioButton.h"
#include "ScreenRecordCheckBox.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QIcon>
#include <QGraphicsDropShadowEffect>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QLineEdit>
#include <QDir>
#include <QFileDialog>
#include <QScreen>
#include <QGuiApplication>
#include <QShowEvent>
#include <QVBoxLayout>

namespace {
QPushButton* optionButton(const QString& text, QWidget* parent) {
  auto* button = new QPushButton(text, parent);
  button->setCheckable(true);
  button->setMinimumHeight(46);
  return button;
}
}  // namespace

#ifdef Q_OS_MACOS
void setMacWindowCloseOnly(WId windowId);
#endif

ScreenRecordSetupDialog::ScreenRecordSetupDialog(QWidget* parent) : QDialog(parent) {
  setWindowTitle(tr("录屏"));
  setModal(true);
  setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint |
                 Qt::WindowCloseButtonHint);
  setStyleSheet(
      "QDialog { background: #ffffff; }"
      "QLabel#title { font-size: 18px; font-weight: 700; color: #20232d; }"
      "QLabel#label { font-size: 14px; font-weight: 600; color: #20232d; }"
      "QPushButton#mode { background: #f4f5f8; border: 1px solid transparent; border-radius: 8px; "
      "font-size: 14px; font-weight: 600; color: #353a47; }"
      "QPushButton#mode:hover { background: #eef1f8; }"
      "QPushButton#mode:checked { background: #f0f3ff; border-color: #dce3ff; color: #516cff; }"
      "QPushButton#confirm { background: #5b73ff; border: none; border-radius: 7px; color: white; "
      "font-size: 15px; font-weight: 600; min-height: 38px; }"
      "QLineEdit { border: 1px solid #dce0eb; border-radius: 5px; padding: 6px;"
      " color: #20232d; background: white; }"
      "QPushButton#browse { border: none; border-radius: 5px; padding: 7px 10px;"
      " background: #edf0ff; color: #425ccc; }"
      "QPushButton#browse:hover { background: #dce3ff; }"
      "QPushButton#gear { background: transparent; border: none; border-radius: 6px; }"
      "QPushButton#gear:hover { background: #f1f3f8; }"
      "QPushButton#gear:pressed { background: #e7eaf1; }"
      "QFrame#settings { background: #ffffff; border: 1px solid #ffffff; border-radius: 8px; }");

  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(24, 14, 24, 16);
  root->setSizeConstraint(QLayout::SetFixedSize);
  root->setSpacing(10);
  // Keep the same usable width when sound controls disappear in GIF mode.
  root->addStrut(418);
  auto* titleRow = new QHBoxLayout;
  auto* title = new QLabel(tr("录屏"), this);
  title->setObjectName("title");
  titleRow->addWidget(title);
  titleRow->addStretch();
  settings_ = new QPushButton(this);
  settings_->setObjectName("gear");
  settings_->setIcon(QIcon(":/player-icons/record-settings.svg"));
  settings_->setIconSize(QSize(20, 20));
  settings_->setFixedSize(30, 30);
  settings_->setToolTip(tr("录制设置"));
  titleRow->addWidget(settings_);
  root->addLayout(titleRow);

  auto* format = new QHBoxLayout;
  auto* formatLabel = new QLabel(tr("录制格式"), this);
  formatLabel->setObjectName("label");
  format->addWidget(formatLabel);
  format->addSpacing(18);
  mp4_ = new ScreenRecordRadioButton(tr("MP4"), this);
  mp4_->setChecked(true);
  gif_ = new ScreenRecordRadioButton(tr("GIF"), this);
  format->addWidget(mp4_);
  format->addSpacing(22);
  format->addWidget(gif_);
  format->addStretch();
  root->addLayout(format);

  mp4_->setObjectName("mp4Format");
  gif_->setObjectName("gifFormat");
  formatHint_ = new QLabel(this);
  formatHint_->setStyleSheet("color: #636b7d; font-size: 13px;");
  root->addWidget(formatHint_);
  soundOptions_ = new QWidget(this);
  auto* sound = new QHBoxLayout(soundOptions_);
  sound->setContentsMargins(0, 0, 0, 0);
  systemAudio_ = new ScreenRecordCheckBox(tr("录制系统声音"), soundOptions_);
  microphone_ = new ScreenRecordCheckBox(tr("录制麦克风"), soundOptions_);
  systemAudio_->setObjectName("systemAudio");
  microphone_->setObjectName("microphone");
  sound->addWidget(systemAudio_);
  sound->addWidget(microphone_);
  root->addWidget(soundOptions_);
  auto* modes = new QHBoxLayout;
  modes->setSpacing(12);
  area_ = optionButton(tr("选区录制"), this);
  area_->setObjectName("mode");
  area_->setChecked(true);
  fullScreen_ = optionButton(tr("全屏录制"), this);
  fullScreen_->setObjectName("mode");
  auto* modeGroup = new QButtonGroup(this);
  modeGroup->addButton(area_);
  modeGroup->addButton(fullScreen_);
  modes->addWidget(area_);
  modes->addWidget(fullScreen_);
  root->addLayout(modes);
#ifdef ASTER_X11
  auto* keyHint = new QLabel(
      tr("录制区内的工具栏会自动隐藏。\nCtrl+Alt+Shift+P 暂停或继续，Ctrl+Alt+Shift+X 停止。"),
      this);
  keyHint->setStyleSheet("color: #636b7d; font-size: 13px;");
  root->addWidget(keyHint);
#endif
  auto* destination = new QHBoxLayout;
  directory_ = new QLineEdit(this);
  directory_->setObjectName("recordDirectory");
  directory_->setClearButtonEnabled(true);
  connect(directory_, &QLineEdit::textChanged, directory_, &QLineEdit::setToolTip);
  directory_->setPlaceholderText(tr("保存到默认媒体库"));
  auto* browse = new QPushButton(tr("选择目录…"), this);
  browse->setObjectName("browse");
  destination->addWidget(directory_, 1);
  destination->addWidget(browse);
  root->addLayout(destination);
  connect(browse, &QPushButton::clicked, this, [this] {
    const QString path =
        QFileDialog::getExistingDirectory(this, tr("选择录屏目录"), directory_->text());
    if (!path.isEmpty()) directory_->setText(QDir::toNativeSeparators(path));
  });
  confirm_ = new QPushButton(tr("确认"), this);
  confirm_->setObjectName("confirm");
  root->addWidget(confirm_);

  // Use a transparent outer window with Level3 shadow
  // margins; the 214×279 white card is a child, not the popup itself.
  settingsPopup_ =
      new QWidget(this, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
  settingsPopup_->setAttribute(Qt::WA_TranslucentBackground);
  settingsPopup_->setObjectName("settingsPopup");
  // Shadow spacing: L20 / T15 / R20 / B25.
  // The asymmetric bottom space is required for the 0,6 drop offset.
  settingsPopup_->setFixedSize(254, 319);
  auto* popupLayout = new QVBoxLayout(settingsPopup_);
  popupLayout->setContentsMargins(20, 15, 20, 25);
  popupLayout->setSpacing(0);
  settingsPanel_ = new QFrame(settingsPopup_);
  settingsPanel_->setObjectName("settings");
  // Menu client dimensions (logical pixels).
  settingsPanel_->setFixedSize(214, 279);
  // settingsPopup_ is a separate top-level Qt::Popup and therefore does not
  // inherit this dialog's local stylesheet. Load this rule
  // globally; bind it directly here to keep the card opaque inside the
  // translucent shadow shell.
  settingsPanel_->setAttribute(Qt::WA_StyledBackground, true);
  settingsPanel_->setStyleSheet(
      "QFrame { background-color: #ffffff; border: 1px solid #ffffff; "
      "border-radius: 8px; }");
  auto* shadow = new QGraphicsDropShadowEffect(settingsPanel_);
  // CommonShadow::Level3 on macOS: box-shadow 0px 6px 40px rgba(0,0,0,.12).
  shadow->setBlurRadius(40);
  shadow->setOffset(0, 6);
  shadow->setColor(QColor(0, 0, 0, 31));
  settingsPanel_->setGraphicsEffect(shadow);
  popupLayout->addWidget(settingsPanel_);
  auto* settingLayout = new QVBoxLayout(settingsPanel_);
  settingLayout->setContentsMargins(12, 6, 12, 6);
  settingLayout->setSpacing(2);
  auto* settingTitle = new QLabel(tr("录制设置"), settingsPanel_);
  settingTitle->setObjectName("title");
  settingTitle->setStyleSheet("font-size: 14px;");
  settingTitle->setFixedHeight(36);
  settingLayout->addWidget(settingTitle);
  cursor_ = new ScreenRecordCheckBox(tr("显示鼠标指针"), settingsPanel_);
  cursor_->setChecked(true);
  hideWindow_ = new ScreenRecordCheckBox(tr("隐藏 AsterViewX"), settingsPanel_);
  countdown_ = new ScreenRecordCheckBox(tr("显示倒计时"), settingsPanel_);
  countdown_->setChecked(true);
  settingLayout->addWidget(cursor_);
  settingLayout->addWidget(hideWindow_);
  settingLayout->addWidget(countdown_);
  auto* line = new QFrame(settingsPanel_);
  line->setFixedHeight(1);
  line->setFrameShape(QFrame::HLine);
  line->setStyleSheet("color: #e1e4eb;");
  settingLayout->addWidget(line);
  frameRates_ = new QWidget(settingsPanel_);
  auto* rates = new QVBoxLayout(frameRates_);
  rates->setContentsMargins(0, 0, 0, 0);
  rates->setSpacing(2);
  auto* fpsLabel = new QLabel(tr("视频帧率"), frameRates_);
  fpsLabel->setObjectName("label");
  fpsLabel->setFixedHeight(30);
  rates->addWidget(fpsLabel);
  fps30_ = new ScreenRecordRadioButton(tr("30 fps"), frameRates_);
  fps60_ = new ScreenRecordRadioButton(tr("60 fps"), frameRates_);
  fps30_->setFixedHeight(32);
  fps60_->setFixedHeight(32);
  rates->addWidget(fps30_);
  rates->addWidget(fps60_);
  settingLayout->addWidget(frameRates_);
  settingLayout->addStretch();

  QSettings persisted;
  directory_->setText(
      QDir::toNativeSeparators(persisted.value("screenRecord/directory").toString()));
  systemAudio_->setChecked(persisted.value("screenRecord/systemAudio", false).toBool());
  microphone_->setChecked(persisted.value("screenRecord/microphone", false).toBool());
  const bool gifFormat = persisted.value("screenRecord/format", "mp4").toString() == "gif";
  mp4_->setChecked(!gifFormat);
  gif_->setChecked(gifFormat);
  area_->setChecked(!persisted.value("screenRecord/fullScreen", false).toBool());
  fullScreen_->setChecked(persisted.value("screenRecord/fullScreen", false).toBool());
  cursor_->setChecked(persisted.value("screenRecord/showCursor", true).toBool());
  hideWindow_->setChecked(persisted.value("screenRecord/hideMainWindow", false).toBool());
  countdown_->setChecked(persisted.value("screenRecord/showCountdown", true).toBool());
  fps30_->setChecked(persisted.value("screenRecord/fps", 30).toInt() != 60);
  fps60_->setChecked(!fps30_->isChecked());

  auto bindRadioPair = [this](ScreenRecordRadioButton* first, ScreenRecordRadioButton* second) {
    QObject::connect(first, &ScreenRecordRadioButton::clicked, first, [first, second] {
      first->setChecked(true, true);
      second->setChecked(false, true);
    });
    QObject::connect(second, &ScreenRecordRadioButton::clicked, second, [first, second] {
      second->setChecked(true, true);
      first->setChecked(false, true);
    });
  };
  bindRadioPair(mp4_, gif_);
  bindRadioPair(fps30_, fps60_);
  connect(gif_, &ScreenRecordRadioButton::toggled, this, &ScreenRecordSetupDialog::updateFormat);
  connect(fps60_, &ScreenRecordRadioButton::toggled, this, &ScreenRecordSetupDialog::updateFormat);
  updateFormat();

  connect(settings_, &QPushButton::clicked, this, &ScreenRecordSetupDialog::showSettings);
  connect(confirm_, &QPushButton::clicked, this, [this] {
    const auto selected = options();
    if (!selected.outputDirectory.isEmpty() && !QDir::isAbsolutePath(selected.outputDirectory)) {
      QMessageBox::warning(this, tr("录屏目录"), tr("请使用绝对路径，或清空后使用默认目录。"));
      return;
    }
    QSettings persisted;
    persisted.setValue("screenRecord/format",
                       selected.format == ScreenRecordOptions::Format::Gif ? "gif" : "mp4");
    persisted.setValue("screenRecord/fullScreen", selected.fullScreen);
    persisted.setValue("screenRecord/showCursor", selected.showCursor);
    persisted.setValue("screenRecord/hideMainWindow", selected.hideMainWindow);
    persisted.setValue("screenRecord/showCountdown", selected.showCountdown);
    persisted.setValue("screenRecord/fps", selected.fps);
    persisted.setValue("screenRecord/directory", selected.outputDirectory);
    persisted.setValue("screenRecord/systemAudio", systemAudio_->isChecked());
    persisted.setValue("screenRecord/microphone", microphone_->isChecked());
    emit recordingConfigured(selected);
    accept();
  });
}

ScreenRecordOptions ScreenRecordSetupDialog::options() const {
  ScreenRecordOptions result;
  result.format =
      gif_->isChecked() ? ScreenRecordOptions::Format::Gif : ScreenRecordOptions::Format::Mp4;
  result.fullScreen = fullScreen_->isChecked();
  result.showCursor = cursor_->isChecked();
  result.hideMainWindow = hideWindow_->isChecked();
  result.showCountdown = countdown_->isChecked();
  result.fps = fps60_->isChecked() ? 60 : 30;
  result.systemAudio = !result.gif() && systemAudio_->isChecked();
  result.microphone = !result.gif() && microphone_->isChecked();
  result.outputDirectory = QDir::fromNativeSeparators(directory_->text().trimmed());
  return result;
}

void ScreenRecordSetupDialog::showEvent(QShowEvent* event) {
  QDialog::showEvent(event);
#ifdef Q_OS_MACOS
  setMacWindowCloseOnly(winId());
#endif
}

void ScreenRecordSetupDialog::showSettings() {
  // CommonPopup moves the outer window back by its left/top shadow margins,
  // while the desired anchor belongs to the inner content card.
  const QPoint cardTopLeft = mapToGlobal(
      QPoint(width() - settingsPanel_->width() - 18, settings_->geometry().bottom() + 4));
  settingsPopup_->move(cardTopLeft - QPoint(20, 15));
  settingsPopup_->show();
  settingsPopup_->raise();
}

void ScreenRecordSetupDialog::updateFormat() {
  const auto selected = options();
  soundOptions_->setVisible(!selected.gif());
  frameRates_->setVisible(!selected.gif());
  const int height = selected.gif() ? 162 : 279;
  settingsPanel_->setFixedHeight(height);
  settingsPopup_->setFixedHeight(height + 40);
  formatHint_->setText(
      selected.gif()
          ? tr("10 fps · 无声动图 · 最长录制 3 分钟")
          : tr("%1 fps · 最长录制 30 分钟 · 可同时录制两种声音").arg(selected.frameRate()));
}
