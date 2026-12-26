#include "ScreenRecordSetupDialog.h"
#include "AppStartup.h"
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
#include <QStyleOptionFrame>
#include <QStylePainter>
#include <QVBoxLayout>

namespace {
// Preserve the actual path for editing, validation and copying. When the
// field is idle, show both the drive and the destination folder.
class DirectoryEdit final : public QLineEdit {
 public:
  using QLineEdit::QLineEdit;

 protected:
  void paintEvent(QPaintEvent* event) override {
    if (hasFocus() || text().isEmpty() || hasSelectedText()) {
      QLineEdit::paintEvent(event);
      return;
    }
    QStyleOptionFrame option;
    initStyleOption(&option);
    QRect area = style()->subElementRect(QStyle::SE_LineEditContents, &option, this);
    const int clearWidth = style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, this) + 8;
    area.adjust(2, 0, -clearWidth, 0);
    QStylePainter painter(this);
    painter.drawPrimitive(QStyle::PE_PanelLineEdit, option);
    painter.setPen(palette().color(QPalette::Text));
    painter.drawText(area, Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideMiddle, area.width()));
  }
};

QPushButton* optionButton(const QString& text, QWidget* parent) {
  auto* button = new QPushButton(text, parent);
  button->setCheckable(true);
  button->setCursor(Qt::PointingHandCursor);
  button->setIconSize(QSize(21, 21));
  return button;
}
}  // namespace

#ifdef Q_OS_MACOS
void setMacWindowCloseOnly(WId windowId);
#endif

ScreenRecordSetupDialog::ScreenRecordSetupDialog(QWidget* parent) : QDialog(parent) {
  setWindowTitle(tr("Record screen"));
  setModal(true);
  setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint |
                 Qt::WindowCloseButtonHint);
  setObjectName("recordSetup");

  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(24, 18, 24, 22);
  root->setSizeConstraint(QLayout::SetFixedSize);
  root->setSpacing(14);
  // Keep the same usable width when sound controls disappear in GIF mode.
  root->addStrut(424);
  auto* titleRow = new QHBoxLayout;
  auto* title = new QLabel(tr("Screen recording"), this);
  title->setObjectName("title");
  titleRow->addWidget(title);
  titleRow->addStretch();
  settings_ = new QPushButton(this);
  settings_->setObjectName("gear");
  settings_->setIcon(QIcon(":/player-icons/record-settings.svg"));
  settings_->setIconSize(QSize(20, 20));
  settings_->setFixedSize(34, 34);
  settings_->setAutoDefault(false);
  settings_->setCursor(Qt::PointingHandCursor);
  settings_->setAccessibleName(tr("Recording settings"));
  settings_->setToolTip(tr("Recording settings"));
  titleRow->addWidget(settings_);
  root->addLayout(titleRow);

  auto* modes = new QHBoxLayout;
  modes->setSpacing(12);
  area_ = optionButton(tr("Selected area"), this);
  area_->setObjectName("mode");
  area_->setIcon(QIcon(":/player-icons/area.svg"));
  area_->setChecked(true);
  fullScreen_ = optionButton(tr("Full screen"), this);
  fullScreen_->setObjectName("mode");
  fullScreen_->setIcon(QIcon(":/player-icons/fullscreen.svg"));
  auto* modeGroup = new QButtonGroup(this);
  modeGroup->addButton(area_);
  modeGroup->addButton(fullScreen_);
  modes->addWidget(area_);
  modes->addWidget(fullScreen_);
  root->addLayout(modes);

  const auto fieldLabel = [](const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName("label");
    label->setMinimumWidth(74);
    return label;
  };
  auto* format = new QHBoxLayout;
  format->setSpacing(12);
  format->addWidget(fieldLabel(tr("Format"), this));
  mp4_ = new ScreenRecordRadioButton(tr("MP4"), this);
  gif_ = new ScreenRecordRadioButton(tr("GIF"), this);
  mp4_->setObjectName("mp4Format");
  gif_->setObjectName("gifFormat");
  format->addWidget(mp4_);
  format->addWidget(gif_);
  format->addStretch();
  formatHint_ = new QLabel(this);
  formatHint_->setObjectName("formatHint");
  format->addWidget(formatHint_);
  root->addLayout(format);

  soundOptions_ = new QWidget(this);
  auto* sound = new QHBoxLayout(soundOptions_);
  sound->setContentsMargins(0, 0, 0, 0);
  sound->setSpacing(12);
  sound->addWidget(fieldLabel(tr("Audio"), soundOptions_));
  systemAudio_ = new ScreenRecordCheckBox(tr("System audio"), soundOptions_);
  microphone_ = new ScreenRecordCheckBox(tr("Microphone"), soundOptions_);
  systemAudio_->setObjectName("systemAudio");
  microphone_->setObjectName("microphone");
  sound->addWidget(systemAudio_);
  sound->addWidget(microphone_);
  root->addWidget(soundOptions_);

#ifdef ASTER_X11
  auto* keyHint = new QLabel(
      tr("The toolbar hides if it overlaps the recording area.\n"
         "Ctrl+Alt+Shift+P to pause or resume, Ctrl+Alt+Shift+X to stop."),
      this);
  keyHint->setObjectName("keyHint");
  root->addWidget(keyHint);
#endif
  auto* destination = new QHBoxLayout;
  destination->setSpacing(10);
  destination->addWidget(fieldLabel(tr("Save to"), this));
  directory_ = new DirectoryEdit(this);
  directory_->setObjectName("recordDirectory");
  directory_->setClearButtonEnabled(true);
  connect(directory_, &QLineEdit::textChanged, directory_, &QLineEdit::setToolTip);
  directory_->setAccessibleName(tr("Save to"));
  auto* browse = new QPushButton(tr("Browse…"), this);
  browse->setCursor(Qt::PointingHandCursor);
  browse->setObjectName("browse");
  destination->addWidget(directory_, 1);
  destination->addWidget(browse);
  root->addLayout(destination);
  connect(browse, &QPushButton::clicked, this, [this] {
    const QString path =
        QFileDialog::getExistingDirectory(this, tr("Choose a recording folder"), directory_->text());
    if (!path.isEmpty()) directory_->setText(QDir::toNativeSeparators(path));
  });
  root->addSpacing(2);
  confirm_ = new QPushButton(tr("Next"), this);
  confirm_->setCursor(Qt::PointingHandCursor);
  confirm_->setDefault(true);
  confirm_->setObjectName("confirm");
  root->addWidget(confirm_);

  settingsPopup_ =
      new QWidget(this, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
  settingsPopup_->setAttribute(Qt::WA_TranslucentBackground);
  settingsPopup_->setObjectName("settingsPopup");
  auto* popupLayout = new QVBoxLayout(settingsPopup_);
  popupLayout->setContentsMargins(16, 12, 16, 20);
  popupLayout->setSizeConstraint(QLayout::SetFixedSize);
  settingsPanel_ = new QFrame(settingsPopup_);
  settingsPanel_->setObjectName("settingsPanel");
  settingsPanel_->setMinimumWidth(218);
  auto* shadow = new QGraphicsDropShadowEffect(settingsPanel_);
  shadow->setBlurRadius(24);
  shadow->setOffset(0, 6);
  shadow->setColor(QColor(0, 0, 0, 125));
  settingsPanel_->setGraphicsEffect(shadow);
  popupLayout->addWidget(settingsPanel_);
  auto* settingLayout = new QVBoxLayout(settingsPanel_);
  settingLayout->setContentsMargins(16, 14, 16, 12);
  settingLayout->setSpacing(5);
  auto* settingTitle = new QLabel(tr("Recording settings"), settingsPanel_);
  settingTitle->setObjectName("title");
  settingTitle->setMinimumHeight(28);
  settingLayout->addWidget(settingTitle);
  cursor_ = new ScreenRecordCheckBox(tr("Show mouse pointer"), settingsPanel_);
  cursor_->setChecked(true);
  hideWindow_ = new ScreenRecordCheckBox(tr("Hide AsterViewX"), settingsPanel_);
  countdown_ = new ScreenRecordCheckBox(tr("Show countdown"), settingsPanel_);
  countdown_->setChecked(true);
  settingLayout->addWidget(cursor_);
  settingLayout->addWidget(hideWindow_);
  settingLayout->addWidget(countdown_);
  frameRates_ = new QWidget(settingsPanel_);
  frameRates_->setObjectName("frameRates");
  auto* rates = new QVBoxLayout(frameRates_);
  rates->setContentsMargins(0, 8, 0, 0);
  rates->setSpacing(4);
  auto* fpsLabel = new QLabel(tr("Frame rate"), frameRates_);
  fpsLabel->setObjectName("label");
  fpsLabel->setFixedHeight(30);
  rates->addWidget(fpsLabel);
  fps30_ = new ScreenRecordRadioButton(tr("30 fps"), frameRates_);
  fps60_ = new ScreenRecordRadioButton(tr("60 fps"), frameRates_);
  auto* rateChoices = new QHBoxLayout;
  rateChoices->addWidget(fps30_);
  rateChoices->addWidget(fps60_);
  rates->addLayout(rateChoices);
  settingLayout->addWidget(frameRates_);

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

  connect(gif_, &ScreenRecordRadioButton::toggled, this, &ScreenRecordSetupDialog::updateFormat);
  connect(fps60_, &ScreenRecordRadioButton::toggled, this, &ScreenRecordSetupDialog::updateFormat);
  updateFormat();

  connect(settings_, &QPushButton::clicked, this, &ScreenRecordSetupDialog::showSettings);
  connect(confirm_, &QPushButton::clicked, this, [this] {
    const auto selected = options();
    if (!selected.outputDirectory.isEmpty() && !QDir::isAbsolutePath(selected.outputDirectory)) {
      QMessageBox::warning(this, tr("Recording folder"),
                           tr("Use an absolute path or leave the field blank to use the default folder."));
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
  styleSettingsTitleBar(this);
#ifdef Q_OS_MACOS
  setMacWindowCloseOnly(winId());
#endif
}

void ScreenRecordSetupDialog::showSettings() {
  settingsPopup_->adjustSize();
  const QMargins margins = settingsPopup_->layout()->contentsMargins();
  QPoint origin = settings_->mapToGlobal(QPoint(settings_->width(), settings_->height() + 6));
  origin -= QPoint(settingsPanel_->width() + margins.left(), margins.top());
  if (auto* screen = QGuiApplication::screenAt(settings_->mapToGlobal(settings_->rect().center()))) {
    const auto bounds = screen->availableGeometry();
    origin.setX(qMax(bounds.left(), qMin(origin.x(), bounds.right() + 1 - settingsPopup_->width())));
    origin.setY(qMax(bounds.top(), qMin(origin.y(), bounds.bottom() + 1 - settingsPopup_->height())));
  }
  settingsPopup_->move(origin);
  settingsPopup_->show();
  settingsPopup_->raise();
}

void ScreenRecordSetupDialog::updateFormat() {
  const auto selected = options();
  soundOptions_->setVisible(!selected.gif());
  frameRates_->setVisible(!selected.gif());
  directory_->setPlaceholderText(selected.gif() ? tr("Default screenshot folder") : tr("Default recording folder"));
  formatHint_->setText(selected.gif()
      ? tr("10 fps · Silent · Up to 3 min")
      : tr("%1 fps · Up to 30 min").arg(selected.frameRate()));
}
