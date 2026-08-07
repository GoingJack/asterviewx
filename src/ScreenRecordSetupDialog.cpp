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
  setFixedSize(430, 220);
  setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint |
                 Qt::WindowCloseButtonHint);
  setStyleSheet(
      "QDialog { background: #ffffff; }"
      "QLabel#title { font-size: 18px; font-weight: 700; color: #20232d; }"
      "QLabel#label { font-size: 14px; font-weight: 600; color: #20232d; }"
      "QPushButton#mode { background: #f4f5f8; border: 1px solid transparent; border-radius: 8px; font-size: 14px; font-weight: 600; color: #353a47; }"
      "QPushButton#mode:hover { background: #eef1f8; }"
      "QPushButton#mode:checked { background: #f0f3ff; border-color: #dce3ff; color: #516cff; }"
      "QPushButton#confirm { background: #5b73ff; border: none; border-radius: 7px; color: white; font-size: 15px; font-weight: 600; min-height: 38px; }"
      "QPushButton#gear { background: transparent; border: none; border-radius: 6px; }"
      "QPushButton#gear:hover { background: #f1f3f8; }"
      "QPushButton#gear:pressed { background: #e7eaf1; }"
      "QFrame#settings { background: #ffffff; border: 1px solid #ffffff; border-radius: 8px; }");

  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(24, 14, 24, 16);
  root->setSpacing(8);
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
  auto* formatLabel = new QLabel(tr("录制格式"), this); formatLabel->setObjectName("label");
  format->addWidget(formatLabel); format->addSpacing(18);
  mp4_ = new ScreenRecordRadioButton(tr("MP4"), this); mp4_->setChecked(true);
  gif_ = new ScreenRecordRadioButton(tr("GIF"), this);
  format->addWidget(mp4_); format->addSpacing(22); format->addWidget(gif_); format->addStretch();
  root->addLayout(format);

  auto* modes = new QHBoxLayout; modes->setSpacing(12);
  area_ = optionButton(tr("选区录制"), this); area_->setObjectName("mode"); area_->setChecked(true);
  fullScreen_ = optionButton(tr("全屏录制"), this); fullScreen_->setObjectName("mode");
  auto* modeGroup = new QButtonGroup(this); modeGroup->addButton(area_); modeGroup->addButton(fullScreen_);
  modes->addWidget(area_); modes->addWidget(fullScreen_); root->addLayout(modes);
  confirm_ = new QPushButton(tr("确认"), this); confirm_->setObjectName("confirm"); root->addWidget(confirm_);

  // Use a transparent outer window with Level3 shadow
  // margins; the 214×279 white card is a child, not the popup itself.
  settingsPopup_ = new QWidget(nullptr, Qt::Popup | Qt::FramelessWindowHint |
                                        Qt::NoDropShadowWindowHint);
  settingsPopup_->setAttribute(Qt::WA_TranslucentBackground);
  settingsPopup_->setObjectName("settingsPopup");
  // Shadow spacing: L20 / T15 / R20 / B25.
  // The asymmetric bottom space is required for the 0,6 drop offset.
  settingsPopup_->setFixedSize(254, 319);
  auto* popupLayout = new QVBoxLayout(settingsPopup_);
  popupLayout->setContentsMargins(20, 15, 20, 25);
  popupLayout->setSpacing(0);
  settingsPanel_ = new QFrame(settingsPopup_); settingsPanel_->setObjectName("settings");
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
  auto* settingLayout = new QVBoxLayout(settingsPanel_); settingLayout->setContentsMargins(12, 6, 12, 6); settingLayout->setSpacing(2);
  auto* settingTitle = new QLabel(tr("录制设置"), settingsPanel_); settingTitle->setObjectName("title"); settingTitle->setStyleSheet("font-size: 14px;"); settingTitle->setFixedHeight(36); settingLayout->addWidget(settingTitle);
  cursor_ = new ScreenRecordCheckBox(tr("显示鼠标指针"), settingsPanel_); cursor_->setChecked(true);
  hideWindow_ = new ScreenRecordCheckBox(tr("隐藏 AsterViewX"), settingsPanel_);
  countdown_ = new ScreenRecordCheckBox(tr("显示倒计时"), settingsPanel_); countdown_->setChecked(true);
  settingLayout->addWidget(cursor_); settingLayout->addWidget(hideWindow_); settingLayout->addWidget(countdown_);
  auto* line = new QFrame(settingsPanel_); line->setFixedHeight(1); line->setFrameShape(QFrame::HLine); line->setStyleSheet("color: #e1e4eb;"); settingLayout->addWidget(line);
  auto* fpsLabel = new QLabel(tr("视频帧率"), settingsPanel_); fpsLabel->setObjectName("label"); fpsLabel->setFixedHeight(36); settingLayout->addWidget(fpsLabel);
  fps30_ = new ScreenRecordRadioButton(tr("30 fps"), settingsPanel_); fps60_ = new ScreenRecordRadioButton(tr("60 fps"), settingsPanel_); fps30_->setChecked(true);
  fps30_->setFixedHeight(36); fps60_->setFixedHeight(36);
  settingLayout->addWidget(fps30_); settingLayout->addWidget(fps60_); settingLayout->addStretch();

  QSettings persisted;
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

  auto bindRadioPair = [](ScreenRecordRadioButton* first, ScreenRecordRadioButton* second) {
    QObject::connect(first, &ScreenRecordRadioButton::clicked, first, [first, second] {
      first->setChecked(true, true); second->setChecked(false, true);
    });
    QObject::connect(second, &ScreenRecordRadioButton::clicked, second, [first, second] {
      second->setChecked(true, true); first->setChecked(false, true);
    });
  };
  bindRadioPair(mp4_, gif_);
  bindRadioPair(fps30_, fps60_);

  connect(settings_, &QPushButton::clicked, this, &ScreenRecordSetupDialog::showSettings);
  connect(confirm_, &QPushButton::clicked, this, [this] {
    const auto selected = options();
    QSettings persisted;
    persisted.setValue("screenRecord/format", selected.format == ScreenRecordOptions::Format::Gif ? "gif" : "mp4");
    persisted.setValue("screenRecord/fullScreen", selected.fullScreen);
    persisted.setValue("screenRecord/showCursor", selected.showCursor);
    persisted.setValue("screenRecord/hideMainWindow", selected.hideMainWindow);
    persisted.setValue("screenRecord/showCountdown", selected.showCountdown);
    persisted.setValue("screenRecord/fps", selected.fps);
    emit recordingConfigured(selected);
    accept();
  });
}

ScreenRecordOptions ScreenRecordSetupDialog::options() const {
  ScreenRecordOptions result;
  result.format = gif_->isChecked() ? ScreenRecordOptions::Format::Gif
                                    : ScreenRecordOptions::Format::Mp4;
  result.fullScreen = fullScreen_->isChecked();
  result.showCursor = cursor_->isChecked();
  result.hideMainWindow = hideWindow_->isChecked();
  result.showCountdown = countdown_->isChecked();
  result.fps = fps60_->isChecked() ? 60 : 30;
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

void ScreenRecordSetupDialog::updateModeStyle() {}
