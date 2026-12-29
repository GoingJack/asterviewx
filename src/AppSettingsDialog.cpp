#include "AppSettingsDialog.h"

#include "AppStartup.h"
#include "GlobalShortcut.h"
#include "ScreenRecordCheckBox.h"

#include <QAction>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyleOptionFrame>
#include <QStylePainter>
#include <QTabBar>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#include "OcrTesseract.h"

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QTimer>
#include <utility>
#include <windows.h>
#endif

namespace {
Qt::KeyboardModifier modifierForKey(int key) {
  switch (key) {
    case Qt::Key_Control: return Qt::ControlModifier;
    case Qt::Key_Shift: return Qt::ShiftModifier;
    case Qt::Key_Alt: return Qt::AltModifier;
    case Qt::Key_Meta: return Qt::MetaModifier;
    default: return Qt::NoModifier;
  }
}
}  // namespace

// A shortcut is one chord. Capture it immediately without waiting for a
// possible second chord or allowing the player's shortcuts to consume it.
class ShortcutEdit final : public QLineEdit {
 public:
  explicit ShortcutEdit(QWidget* parent) : QLineEdit(parent) {
    setReadOnly(true);
    setAlignment(Qt::AlignCenter);
    setCursor(Qt::PointingHandCursor);
    setContextMenuPolicy(Qt::NoContextMenu);
    setPlaceholderText(AppSettingsDialog::tr("Press a shortcut"));
    auto* choose = addAction(QIcon(":/player-icons/keyboard.svg"), QLineEdit::TrailingPosition);
    choose->setObjectName("chooseKeys");
    choose->setText(AppSettingsDialog::tr("Choose keys with the mouse"));
    choose->setToolTip(choose->text());
    connect(choose, &QAction::triggered, this, &ShortcutEdit::chooseKeys);
  }

  QKeySequence sequence() const { return sequence_; }
  bool previewing() const { return held_ != Qt::NoModifier; }
#ifdef Q_OS_WIN
  void nativeKey(int vk, bool down, const AppSettings* settings);
  void recoverShortcut(const QKeySequence& chord, const AppSettings* settings);
#endif
  void setSequence(const QKeySequence& sequence) {
    held_ = Qt::NoModifier;
    sequence_ = sequence;
    setText(sequence.toString(QKeySequence::NativeText));
    setCursorPosition(0);
  }

 protected:
  bool event(QEvent* event) override {
    if (event->type() == QEvent::ShortcutOverride) {
      event->accept();
      return true;
    }
    return QLineEdit::event(event);
  }

  void keyPressEvent(QKeyEvent* event) override {
    if (event->isAutoRepeat()) return;
    const auto modifier = modifierForKey(event->key());
    if (modifier != Qt::NoModifier) {
      // Include modifiers that were already down when the field gained focus.
      held_ |= modifier | (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier |
                                                Qt::AltModifier | Qt::MetaModifier));
      previewModifiers();
      return;
    }
    switch (event->key()) {
      case Qt::Key_AltGr:
        return;
      case Qt::Key_Escape:
      case Qt::Key_Return:
      case Qt::Key_Enter:
        event->ignore();
        return;
      case Qt::Key_Backspace:
      case Qt::Key_Delete:
        setSequence({});
        return;
      default:
        setSequence(QKeySequence(GlobalShortcut::baseKey(*event) | int(held_ | event->modifiers())));
    }
  }

  void keyReleaseEvent(QKeyEvent* event) override {
    if (event->isAutoRepeat()) return;
    const auto modifier = modifierForKey(event->key());
    if (modifier != Qt::NoModifier && held_.testFlag(modifier)) {
      held_.setFlag(modifier, false);
      previewModifiers();
    }
  }

  void focusOutEvent(QFocusEvent* event) override {
#ifdef Q_OS_WIN
    releasedModifiers_ = {};
    lastPress_ = 0;
#endif
    if (previewing()) setSequence(sequence_);
    QLineEdit::focusOutEvent(event);
  }

  void paintEvent(QPaintEvent* event) override {
    // Keep native text for accessibility. Draw each key separately without
    // disturbing the line edit's focus ring or its keyboard picker button.
    const auto label = text();
    if (label.isEmpty() || label.endsWith('+')) return QLineEdit::paintEvent(event);
#ifdef Q_OS_MACOS
    QStringList parts;
    int pos = 0;
    while (pos < label.size() && QStringLiteral("⌃⌥⇧⌘").contains(label.at(pos)))
      parts << label.mid(pos++, 1);
    if (pos < label.size()) parts << label.mid(pos);
#else
    const auto parts = label.split('+');
#endif
    const int gap = 19;
    const auto metrics = fontMetrics();
    const auto keyWidth = [&](const QString& part) {
      return qMax(24, metrics.horizontalAdvance(part) + 14);
    };
    int total = (int(parts.size()) - 1) * gap;
    for (const auto& part : parts) total += keyWidth(part);
    if (total > width() - 72) return QLineEdit::paintEvent(event);

    QStyleOptionFrame frame;
    initStyleOption(&frame);
    QStylePainter painter(this);
    painter.drawPrimitive(QStyle::PE_PanelLineEdit, frame);
    painter.setRenderHint(QPainter::Antialiasing);
    const int h = qMin(height() - 6, metrics.height() + 6);
    int x = (width() - total) / 2;
    for (const auto& part : parts) {
      const QRect cap(x, (height() - h) / 2, keyWidth(part), h);
      painter.setPen(previewing() ? QColor("#8299ff") : QColor("#45516c"));
      painter.setBrush(previewing() ? QColor("#303f74") : QColor("#242c3e"));
      painter.drawRoundedRect(QRectF(cap).adjusted(.5, .5, -.5, -.5), 4, 4);
      painter.setPen(palette().color(QPalette::Text));
      painter.drawText(cap, Qt::AlignCenter, part);
      x += cap.width();
      if (x < (width() + total) / 2) {
        painter.setPen(QColor("#97a7c4"));
        painter.drawText(QRect(x, cap.top(), gap, h), Qt::AlignCenter, "+");
        x += gap;
      }
    }
  }

 private:
  // A modifier by itself is only a preview. Releasing it without a main
  // key restores the last complete shortcut, even after focus changes.
  void previewModifiers() {
    if (!previewing()) {
      setSequence(sequence_);
      return;
    }
    QString label = QKeySequence(int(held_)).toString(QKeySequence::NativeText);
    if (label.endsWith('+')) label.chop(1);
    setText(label);
  }

  void chooseKeys();
  QKeySequence sequence_;
  Qt::KeyboardModifiers held_;
#ifdef Q_OS_WIN
  int lastPress_ = 0;
  Qt::KeyboardModifiers releasedModifiers_;
  QElapsedTimer lastRelease_;
#endif
};

#ifdef Q_OS_WIN
void ShortcutEdit::nativeKey(int vk, bool down, const AppSettings* settings) {
  if (down) {
    lastPress_ = vk;
    releasedModifiers_ = {};
    return;
  }

  // A modifier can be released just before the main key. Keep it only
  // through that release sequence, never across another key press.
  if (lastRelease_.isValid() && lastRelease_.elapsed() > QApplication::keyboardInputInterval())
    releasedModifiers_ = {};
  switch (vk) {
    case VK_CONTROL: releasedModifiers_ |= Qt::ControlModifier; break;
    case VK_SHIFT: releasedModifiers_ |= Qt::ShiftModifier; break;
    case VK_MENU: releasedModifiers_ |= Qt::AltModifier; break;
    case VK_LWIN:
    case VK_RWIN: releasedModifiers_ |= Qt::MetaModifier; break;
    default: {
      auto modifiers = releasedModifiers_;
      releasedModifiers_ = {};
      if (std::exchange(lastPress_, 0) == vk) return;  // Normal Qt key press.
      if (GetKeyState(VK_CONTROL) & 0x8000) modifiers |= Qt::ControlModifier;
      if (GetKeyState(VK_SHIFT) & 0x8000) modifiers |= Qt::ShiftModifier;
      if (GetKeyState(VK_MENU) & 0x8000) modifiers |= Qt::AltModifier;
      if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) modifiers |= Qt::MetaModifier;
      const int key = vk >= VK_F1 && vk <= VK_F12 ? Qt::Key_F1 + vk - VK_F1 : vk;
      recoverShortcut(QKeySequence(key | int(modifiers)), settings);
      return;
    }
  }
  lastRelease_.start();
}

void ShortcutEdit::recoverShortcut(const QKeySequence& chord, const AppSettings* settings) {
  if (!GlobalShortcut::supported(chord) || settings->registered(chord)) return;
  // Qt may still have key events queued. Only recover a missing combination
  // when Windows confirms someone else owns it.
  QTimer::singleShot(0, this, [this, chord] {
    if (!hasFocus() || sequence_ == chord) return;
    GlobalShortcut probe;
    bool occupied = false;
    if (!probe.setSequence(chord, &occupied) && occupied) setSequence(chord);
  });
}
#endif

// A system-wide shortcut owned by another app may never reach a key event
// handler. Let users check it without triggering the other app or using hooks.
void ShortcutEdit::chooseKeys() {
  QDialog popup(this);
  popup.setWindowTitle(AppSettingsDialog::tr("Choose shortcut"));
  popup.setObjectName("appSettings");
  popup.setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::CustomizeWindowHint |
                       Qt::WindowCloseButtonHint);
  auto* layout = new QVBoxLayout(&popup);
  layout->setContentsMargins(18, 16, 18, 18);
  layout->setSpacing(9);
  layout->setSizeConstraint(QLayout::SetFixedSize);
  layout->addWidget(new QLabel(AppSettingsDialog::tr("Select modifiers, then click a key."), &popup));
  int current = 0;
  if (!sequence_.isEmpty()) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    current = sequence_[0].toCombined();
#else
    current = sequence_[0];
#endif
  }
  QButtonGroup modifiers;
  modifiers.setExclusive(false);
  auto* choices = new QHBoxLayout;
  layout->addLayout(choices);
  auto modifier = [&](const QString& label, Qt::KeyboardModifier flag) {
    auto* toggle = new QPushButton(label, &popup);
    toggle->setCheckable(true);
    toggle->setChecked(current & flag);
    toggle->setAutoDefault(false);
    toggle->setProperty("choice", true);
    modifiers.addButton(toggle, int(flag));
    choices->addWidget(toggle);
  };
#ifdef Q_OS_MACOS
  modifier("⌘ Command", Qt::ControlModifier);
  modifier("⌥ Option", Qt::AltModifier);
  modifier("⇧ Shift", Qt::ShiftModifier);
  modifier("⌃ Control", Qt::MetaModifier);
#else
  modifier("Ctrl", Qt::ControlModifier);
  modifier("Alt", Qt::AltModifier);
  modifier("Shift", Qt::ShiftModifier);
#ifdef Q_OS_WIN
  modifier("Win", Qt::MetaModifier);
#else
  modifier("Super", Qt::MetaModifier);
#endif
#endif
  for (const auto* letters : {"", "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"}) {
    auto* row = new QHBoxLayout;
    row->setSpacing(5);
    row->addStretch();
    const QByteArray keys(letters);
    const int count = keys.isEmpty() ? 12 : int(keys.size());
    for (int i = 0; i < count; ++i) {
      const int code = keys.isEmpty() ? Qt::Key_F1 + i : int(keys.at(i));
      auto* key = new QPushButton(QKeySequence(code).toString(QKeySequence::NativeText), &popup);
      key->setProperty("choice", true);
      key->setAutoDefault(false);
      key->setFixedWidth(38);
      key->setCheckable(true);
      key->setChecked(code == (current & ~int(Qt::KeyboardModifierMask)));
      connect(key, &QPushButton::clicked, &popup, [&, code] {
        int combo = code;
        for (auto* button : modifiers.buttons())
          if (button->isChecked()) combo |= modifiers.id(button);
        setSequence(QKeySequence(combo));
        popup.accept();
      });
      row->addWidget(key);
    }
    row->addStretch();
    layout->addLayout(row);
  }
  styleSettingsTitleBar(&popup);
  popup.exec();
}

AppSettingsDialog::AppSettingsDialog(AppSettings* settings, bool trayAvailable, QWidget* parent)
    : QDialog(parent), settings_(settings) {
  setWindowTitle(tr("Application settings"));
  setObjectName("appSettings");
  setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::CustomizeWindowHint |
                 Qt::WindowCloseButtonHint);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(24, 10, 24, 12);
  layout->setSpacing(8);
  layout->setSizeConstraint(QLayout::SetFixedSize);
  layout->addStrut(484);
  tabs_ = new QTabBar(this);
  tabs_->setObjectName("settingsTabs");
  tabs_->setExpanding(true);
  tabs_->setUsesScrollButtons(false);
  tabs_->setDrawBase(false);
  tabs_->setCursor(Qt::PointingHandCursor);
  tabs_->addTab(tr("General"));
  tabs_->addTab(tr("Video playback"));
  tabs_->addTab(tr("Clipboard history"));
  layout->addWidget(tabs_);
  auto* pages = new QStackedWidget(this);
  auto* general = new QWidget;
  general->setObjectName("generalSettings");
  auto* playback = new QWidget;
  playback->setObjectName("playbackSettings");
  auto* history = new QWidget;
  history->setObjectName("historySettings");
  pages->addWidget(general);
  pages->addWidget(playback);
  pages->addWidget(history);
  connect(tabs_, &QTabBar::currentChanged, pages, &QStackedWidget::setCurrentIndex);
  layout->addWidget(pages);
  auto* root = new QVBoxLayout(general);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(5);

  auto label = [this](const QString& text, const char* name) {
    auto* result = new QLabel(text, this);
    result->setObjectName(name);
    return result;
  };
  auto hint = [&](const QString& text) {
    auto* result = label(text, "hint");
    result->setWordWrap(true);
    root->addWidget(result);
    return result;
  };
  auto separator = [&] {
    auto* rule = new QFrame(this);
    rule->setFixedHeight(1);
    rule->setObjectName("rule");
    root->addWidget(rule);
  };

  struct Choice {
    const char* name;
    QString text;
    QString hint;
  };
  auto choiceRow = [&](const QString& title, const Choice& first, const Choice& second) {
    auto* row = new QHBoxLayout;
    row->addWidget(label(title, "sectionTitle"));
    row->addStretch();
    auto* frame = new QFrame(root->parentWidget());
    frame->setProperty("segments", true);
    auto* segments = new QHBoxLayout(frame);
    segments->setContentsMargins(4, 4, 4, 4);
    segments->setSpacing(4);
    auto* group = new QButtonGroup(frame);
    for (const auto& choice : {first, second}) {
      auto* button = new QPushButton(choice.text, frame);
      button->setObjectName(choice.name);
      button->setCheckable(true);
      group->addButton(button, group->buttons().size());
      button->setAutoDefault(false);
      button->setCursor(Qt::PointingHandCursor);
      button->setToolTip(choice.hint);
      segments->addWidget(button, 1);
    }
    row->addWidget(frame);
    root->addLayout(row);
    return group;
  };

  root->addWidget(label(tr("Language"), "sectionTitle"));
  auto* choices = new QFrame(this);
  choices->setObjectName("languageChoices");
  choices->setProperty("segments", true);
  auto* languageRow = new QHBoxLayout(choices);
  languageRow->setContentsMargins(4, 4, 4, 4);
  languageRow->setSpacing(4);
  languages_ = new QButtonGroup(this);
  int widestLabel = 0;
  const QIcon checkMark(":/player-icons/check.svg");
  auto language = [&](AppSettings::Language value, const QString& title, const char* name) {
    auto* button = new QPushButton(title, choices);
    button->setObjectName(name);
    button->setCheckable(true);
    button->setAutoDefault(false);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setIconSize(QSize(16, 16));
    button->setCursor(Qt::PointingHandCursor);
    button->ensurePolished();
    widestLabel = qMax(widestLabel, button->fontMetrics().horizontalAdvance(title));
    languages_->addButton(button, static_cast<int>(value));
    languageRow->addWidget(button, 1);
    connect(button, &QPushButton::toggled, button, [button, checkMark](bool checked) {
      button->setIcon(checked ? checkMark : QIcon());
    });
    connect(button, &QPushButton::clicked, this, &AppSettingsDialog::updateRestartOption);
    return button;
  };
  using Language = AppSettings::Language;
  language(Language::System, tr("System default"), "languageSystem");
  // Keep endonyms readable even if the user cannot read the current language.
  auto* chinese = language(Language::SimplifiedChinese, QStringLiteral("简体中文"), "languageChinese");
  chinese->setEnabled(AppSettings::resolveLanguage(Language::SimplifiedChinese) ==
                      Language::SimplifiedChinese);
  language(Language::English, QStringLiteral("English"), "languageEnglish");
  // Reserve the check mark and both insets on every segment, even when unchecked.
  for (auto* button : languages_->buttons())
    button->setMinimumWidth(widestLabel + button->iconSize().width() + 4 + 2 * 16);
  root->addWidget(choices);
  restartHint_ = label({}, "hint");
  restartHint_->setWordWrap(true);
  root->addWidget(restartHint_);
  separator();

#ifdef Q_OS_WIN
  auto* engineRow = new QHBoxLayout;
  auto* engineLabel = label(tr("OCR engine"), "sectionTitle");
  ocrEngine_ = new QComboBox(this);
  ocrEngine_->setObjectName("ocrEngine");
  ocrEngine_->setAccessibleName(engineLabel->text());
  engineLabel->setBuddy(ocrEngine_);
  ocrEngine_->addItem(tr("Automatic (Windows first)"), int(Ocr::Engine::Automatic));
  ocrEngine_->addItem(tr("Windows OCR only"), int(Ocr::Engine::Windows));
  ocrEngine_->addItem(tr("Tesseract only"), int(Ocr::Engine::Tesseract));
  engineRow->addWidget(engineLabel);
  engineRow->addStretch();
  engineRow->addWidget(ocrEngine_);
  root->addLayout(engineRow);
  auto* engineHint = hint({});
  const bool bundled = !Ocr::Tesseract::availableLanguages().isEmpty();
  const auto explainEngine = [this, engineHint, bundled] {
    const auto selected = static_cast<Ocr::Engine>(ocrEngine_->currentData().toInt());
    if (selected == Ocr::Engine::Windows)
      engineHint->setText(tr("Uses only the OCR languages installed in Windows."));
    else if (!bundled)
      engineHint->setText(tr("To enable Tesseract, restore the ocr folder from the Windows package."));
    else if (selected == Ocr::Engine::Tesseract)
      engineHint->setText(tr("Uses only the local models in the ocr folder."));
    else
      engineHint->setText(tr("Uses local Tesseract if Windows OCR fails or lacks the selected language."));
  };
  connect(ocrEngine_, qOverload<int>(&QComboBox::currentIndexChanged), this, explainEngine);
  explainEngine();
  separator();
#endif

  root->addWidget(label(tr("Global shortcuts"), "sectionTitle"));
  hint(tr("Click a field to set a shortcut or use the keyboard icon."));

  auto* grid = new QGridLayout;
  grid->setHorizontalSpacing(16);
  grid->setVerticalSpacing(8);
  grid->setColumnStretch(2, 1);
  auto row = [&](int index, const QString& name, const QString& icon, const QString& prefix,
                 ShortcutEdit*& editor) {
    auto* glyph = new QLabel(this);
    glyph->setPixmap(QIcon(":/player-icons/" + icon + ".svg").pixmap(18, 18));
    grid->addWidget(glyph, index, 0);
    auto* text = new QLabel(name, this);
    editor = new ShortcutEdit(this);
    editor->setAccessibleName(name);
    editor->setObjectName(prefix + "Key");
    editor->setMinimumWidth(178);
    text->setBuddy(editor);
    grid->addWidget(text, index, 1);
    grid->addWidget(editor, index, 2);
  };
  row(0, tr("Screenshot"), "capture", "screenshot", screenshot_);
  row(1, tr("Record screen"), "record", "recording", recording_);
  root->addLayout(grid);
  hint(tr("Use the recording shortcut to open setup or stop and save."));
  separator();
  screenshotUnits_ = choiceRow(tr("Screenshot size unit"),
      {"screenshotUnitPt", tr("Points (pt)"), tr("Show the selection size on screen")},
      {"screenshotUnitPx", tr("Pixels (px)"), tr("Show the exported image size")});
  separator();
  auto* trayRow = new QHBoxLayout;
#ifdef Q_OS_MACOS
  trayRow->addWidget(label(tr("Menu bar"), "sectionTitle"));
#else
  trayRow->addWidget(label(tr("System tray"), "sectionTitle"));
#endif
  closeToTray_ = new ScreenRecordCheckBox(tr("Keep running when the main window closes"), this);
  closeToTray_->setObjectName("closeToTray");
  closeToTray_->setEnabled(trayAvailable);
  trayRow->addStretch();
  trayRow->addWidget(closeToTray_);
  root->addLayout(trayRow);
  if (!trayAvailable) hint(tr("The system tray is unavailable on this desktop."));
  root->addStretch();

  auto toggle = [&](const char* name, const QString& text) {
    auto* box = new ScreenRecordCheckBox(text, root->parentWidget());
    box->setObjectName(name);
    root->addWidget(box);
    return box;
  };
  root = new QVBoxLayout(playback);
  root->setContentsMargins(0, 4, 0, 0);
  root->setSpacing(9);
  root->addWidget(label(tr("Playback"), "sectionTitle"));
  autoPlay_ = toggle("autoPlay", tr("Play videos automatically when opened"));
  hint(tr("The last video stays paused when you reopen the app."));
  separator();
  renderer_ = choiceRow(tr("Video renderer"),
      {"rendererOpenGL", tr("OpenGL YUV"), tr("Render decoded frames with OpenGL")},
      {"rendererNative", tr("VLC native"), tr("Use VLC's built-in video output")});
  hint(tr("Try VLC native if the video is blank or playback is choppy."));
  separator();
  root->addWidget(label(tr("On-screen information"), "sectionTitle"));
  showFps_ = toggle("showFps", tr("Show frame rate during OpenGL playback"));
  showVideoInfo_ = toggle("showVideoInfo", tr("Show video information"));
  hint(tr("Display the resolution, codec and bitrate in the upper right corner."));
  root->addStretch();

  root = new QVBoxLayout(history);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(7);
  enableHistory_ = toggle("enableHistory", tr("Record clipboard changes from all apps"));
  hint(tr("Only new copies are recorded, including while running in the tray. Pause before copying secrets."));
  grid = new QGridLayout;
  grid->setHorizontalSpacing(16);
  grid->setColumnStretch(2, 1);
  row(0, tr("Global shortcut"), "clipboard", "clipboard", clipboardKey_);
  root->addLayout(grid);
  clipboardStyles_ = choiceRow(tr("Display style"),
      {"clipboardClassic", tr("Classic window"), tr("Split view or compact list with preview")},
      {"clipboardPopup", tr("Quick popup"), tr("Search near the pointer and click once to copy")});
  separator();
  deduplicate_ = toggle("clipboardDeduplicate", tr("Move duplicates to the top"));
  directPaste_ = toggle("clipboardDirectPaste", tr("Show Paste for the previous window"));
  hint(tr("Open history with the shortcut, then choose Paste. Double-click always copies."));
  persistent_ = toggle("clipboardPersistent", tr("Keep history after quitting"));
  hint(tr("Saved locally without encryption. Turning this off deletes saved copies, including pins."));
  auto* limits = new QGridLayout;
  limits->setHorizontalSpacing(12);
  limits->setVerticalSpacing(4);
  auto spin = [&](int col, const QString& caption, const char* name, int maximum) {
    auto* field = new QSpinBox(history);
    field->setRange(1, maximum);
    field->setObjectName(name);
    field->setAccessibleName(caption);
    auto* title = label(caption, "hint");
    title->setBuddy(field);
    limits->addWidget(title, 0, col);
    limits->addWidget(field, 1, col);
    limits->setColumnStretch(col, 1);
    return field;
  };
  limit_ = spin(0, tr("Record limit"), "clipboardLimit", 500);
  imageMiB_ = spin(1, tr("Image cache (MB)"), "clipboardImageMiB", 512);
  days_ = spin(2, tr("Keep for (days)"), "clipboardDays", 365);
  root->addLayout(limits);
  root->addStretch();
  const auto availability = [this] {
    const bool enabled = enableHistory_->isChecked();
    for (auto* option : {deduplicate_, directPaste_, persistent_}) option->setEnabled(enabled);
    limit_->setEnabled(enabled);
    imageMiB_->setEnabled(enabled);
    days_->setEnabled(enabled && persistent_->isChecked());
  };
  connect(enableHistory_, &QCheckBox::toggled, this, availability);
  connect(persistent_, &QCheckBox::toggled, this, availability);
  availability();

  warning_ = label({}, "settingsWarning");
  warning_->setTextFormat(Qt::PlainText);
  warning_->setWordWrap(true);
  layout->addWidget(warning_);

  auto* actions = new QDialogButtonBox(this);
  actions->layout()->setSpacing(8);
  auto* reset = new QPushButton(tr("Restore defaults"), actions);
  reset->setObjectName("resetSettings");
  actions->addButton(reset, QDialogButtonBox::ResetRole);
  restart_ = new QPushButton(tr("Save and restart"), actions);
  restart_->setObjectName("saveAndRestart");
  restart_->setAutoDefault(false);
  actions->addButton(restart_, QDialogButtonBox::ActionRole);
  actions->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
  auto* save = new QPushButton(tr("Save"), actions);
  save->setObjectName("confirm");
  actions->addButton(save, QDialogButtonBox::AcceptRole);
  save->setDefault(true);
  layout->addWidget(actions);

  // Measure all four actions before fill() hides the restart button. On some
  // platforms the translated footer is wider than the language selector.
  actions->ensurePolished();
  actions->setMinimumWidth(actions->sizeHint().width());
  fill(settings_->values());
  connect(reset, &QPushButton::clicked, this, [this] { fill({}); });
  connect(actions, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(actions, &QDialogButtonBox::accepted, this, [this] { saveSettings(false); });
  connect(restart_, &QPushButton::clicked, this, [this] { saveSettings(true); });
  for (auto* field : {screenshot_, recording_, clipboardKey_})
    connect(field, &QLineEdit::textChanged, this, &AppSettingsDialog::check);
  // Native registrations can consume the key before the focused editor gets
  // a key press. Forward registered chords to the active field.
  connect(settings_, &AppSettings::screenshotRequested, this,
          [this] { captureRegisteredKey(settings_->values().screenshot); });
  connect(settings_, &AppSettings::recordingRequested, this,
          [this] { captureRegisteredKey(settings_->values().recording); });
  connect(settings_, &AppSettings::clipboardRequested, this,
          [this] { captureRegisteredKey(settings_->values().clipboardKey); });
  styleSettingsTitleBar(this);
}

void AppSettingsDialog::showClipboardSettings() {
  tabs_->setCurrentIndex(2);
  enableHistory_->setFocus();
}

#ifdef Q_OS_WIN
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
bool AppSettingsDialog::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
#else
bool AppSettingsDialog::nativeEvent(const QByteArray& type, void* message, long* result) {
#endif
  // A registered hotkey can consume WM_KEYDOWN. Windows still sends the
  // release to the foreground dialog, but Qt drops the unpaired key-up.
  const auto* msg = static_cast<MSG*>(message);
  if (msg) {
    const bool down = msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN;
    if ((down || msg->message == WM_KEYUP || msg->message == WM_SYSKEYUP) && isActiveWindow()) {
      for (auto* editor : {screenshot_, recording_, clipboardKey_}) {
        if (editor && editor->hasFocus()) editor->nativeKey(int(msg->wParam), down, settings_);
      }
    }
  }
  return QDialog::nativeEvent(type, message, result);
}
#endif

void AppSettingsDialog::captureRegisteredKey(const QKeySequence& key) {
  for (auto* editor : {screenshot_, recording_, clipboardKey_}) {
    if (editor->hasFocus()) editor->setSequence(key);
  }
}

AppSettings::Preferences AppSettingsDialog::editedValues() const {
  auto values = settings_->values();
  values.screenshot = screenshot_->sequence();
  values.screenshotUnit = static_cast<ScreenshotUnit>(screenshotUnits_->checkedId());
  values.recording = recording_->sequence();
  values.clipboardKey = clipboardKey_->sequence();
  values.clipboardPopup = clipboardStyles_->checkedId() == 1;
  values.clipboard = {enableHistory_->isChecked(), persistent_->isChecked(), directPaste_->isChecked(),
                      deduplicate_->isChecked(), limit_->value(), imageMiB_->value(), days_->value()};
  values.closeToTray = closeToTray_->isChecked();
  values.autoPlay = autoPlay_->isChecked();
  values.nativeRenderer = renderer_->checkedId() == 1;
  values.showFps = showFps_->isChecked();
  values.showVideoInfo = showVideoInfo_->isChecked();
  values.language = static_cast<AppSettings::Language>(languages_->checkedId());
#ifdef Q_OS_WIN
  values.ocrEngine = static_cast<Ocr::Engine>(ocrEngine_->currentData().toInt());
#endif
  return values;
}

void AppSettingsDialog::fill(const AppSettings::Preferences& values) {
  languages_->button(static_cast<int>(values.language))->setChecked(true);
#ifdef Q_OS_WIN
  ocrEngine_->setCurrentIndex(ocrEngine_->findData(int(values.ocrEngine)));
#endif
  screenshot_->setSequence(values.screenshot);
  screenshotUnits_->button(int(values.screenshotUnit))->setChecked(true);
  recording_->setSequence(values.recording);
  clipboardKey_->setSequence(values.clipboardKey);
  clipboardStyles_->button(int(values.clipboardPopup))->setChecked(true);
  const auto& history = values.clipboard;
  enableHistory_->setChecked(history.enabled);
  persistent_->setChecked(history.persistent);
  directPaste_->setChecked(history.directPaste);
  deduplicate_->setChecked(history.deduplicate);
  limit_->setValue(history.limit);
  imageMiB_->setValue(history.imageMiB);
  days_->setValue(history.days);
  closeToTray_->setChecked(values.closeToTray);
  autoPlay_->setChecked(values.autoPlay);
  renderer_->button(int(values.nativeRenderer))->setChecked(true);
  showFps_->setChecked(values.showFps);
  showVideoInfo_->setChecked(values.showVideoInfo);
  updateRestartOption();
  check();
}

void AppSettingsDialog::updateRestartOption() {
  const bool pending = AppSettings::resolveLanguage(editedValues().language) !=
                       AppSettings::activeLanguage();
  restartHint_->setText(pending ? tr("Restarting closes all windows and pinned screenshots.")
                                : tr("Language changes take effect on restart."));
  restart_->setVisible(pending);
}

void AppSettingsDialog::saveSettings(bool restart) {
  const auto values = editedValues();
  const auto& before = settings_->values().clipboard;
  const bool disable = before.enabled && !values.clipboard.enabled;
  if (disable || (before.persistent && !values.clipboard.persistent)) {
    const auto message = disable
        ? tr("Stop recording and delete all history, including pinned records?")
        : tr("Delete all saved records? They will remain in memory until you quit.");
    if (QMessageBox::question(this, tr("Clipboard history"), message, QMessageBox::Yes |
                              QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
  }
  const QString error = settings_->save(values);
  if (!error.isEmpty()) {
    warning_->setText(error);
    warning_->show();
    return;
  }
  restartRequested_ = restart;
  accept();
}

void AppSettingsDialog::check() {
  if (screenshot_->previewing() || recording_->previewing() || clipboardKey_->previewing()) {
    warning_->hide();
    return;
  }
  const auto error = settings_->check(editedValues());
  warning_->setText(error);
  warning_->setVisible(!error.isEmpty());
}
