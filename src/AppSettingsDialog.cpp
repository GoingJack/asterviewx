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
#include <QPushButton>
#include <QStyleOptionFrame>
#include <QStylePainter>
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
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(24, 20, 24, 20);
  root->setSpacing(10);
  root->setSizeConstraint(QLayout::SetFixedSize);
  root->addStrut(484);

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

  root->addWidget(label(tr("Language"), "sectionTitle"));
  auto* choices = new QFrame(this);
  choices->setObjectName("languageChoices");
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
  grid->setVerticalSpacing(12);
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
  warning_ = label({}, "settingsWarning");
  warning_->setTextFormat(Qt::PlainText);
  warning_->setWordWrap(true);
  root->addWidget(warning_);

  separator();
#ifdef Q_OS_MACOS
  root->addWidget(label(tr("Menu bar"), "sectionTitle"));
#else
  root->addWidget(label(tr("System tray"), "sectionTitle"));
#endif
  closeToTray_ = new ScreenRecordCheckBox(tr("Keep running when the main window closes"), this);
  closeToTray_->setObjectName("closeToTray");
  closeToTray_->setEnabled(trayAvailable);
  root->addWidget(closeToTray_);
  if (!trayAvailable) hint(tr("The system tray is unavailable on this desktop."));

  separator();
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
  root->addWidget(actions);

  // Measure all four actions before fill() hides the restart button. On some
  // platforms the translated footer is wider than the language selector.
  actions->ensurePolished();
  actions->setMinimumWidth(actions->sizeHint().width());
  fill(settings_->values());
  connect(reset, &QPushButton::clicked, this, [this] { fill({}); });
  connect(actions, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(actions, &QDialogButtonBox::accepted, this, [this] { saveSettings(false); });
  connect(restart_, &QPushButton::clicked, this, [this] { saveSettings(true); });
  for (auto* field : {screenshot_, recording_})
    connect(field, &QLineEdit::textChanged, this, &AppSettingsDialog::check);
  // Native registrations can consume the key before the focused editor gets
  // a key press. Forward just those two registered chords to the active field.
  connect(settings_, &AppSettings::screenshotRequested, this,
          [this] { captureRegisteredKey(settings_->values().screenshot); });
  connect(settings_, &AppSettings::recordingRequested, this,
          [this] { captureRegisteredKey(settings_->values().recording); });
  styleSettingsTitleBar(this);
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
      for (auto* editor : {screenshot_, recording_}) {
        if (editor && editor->hasFocus()) editor->nativeKey(int(msg->wParam), down, settings_);
      }
    }
  }
  return QDialog::nativeEvent(type, message, result);
}
#endif

void AppSettingsDialog::captureRegisteredKey(const QKeySequence& key) {
  for (auto* editor : {screenshot_, recording_}) {
    if (editor->hasFocus()) editor->setSequence(key);
  }
}

AppSettings::Preferences AppSettingsDialog::editedValues() const {
  auto values = settings_->values();
  values.screenshot = screenshot_->sequence();
  values.recording = recording_->sequence();
  values.closeToTray = closeToTray_->isChecked();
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
  recording_->setSequence(values.recording);
  closeToTray_->setChecked(values.closeToTray);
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
  const QString error = settings_->save(editedValues());
  if (!error.isEmpty()) {
    warning_->setText(error);
    warning_->show();
    return;
  }
  restartRequested_ = restart;
  accept();
}

void AppSettingsDialog::check() {
  if (screenshot_->previewing() || recording_->previewing()) {
    warning_->hide();
    return;
  }
  const auto error = settings_->check(editedValues());
  warning_->setText(error);
  warning_->setVisible(!error.isEmpty());
}
