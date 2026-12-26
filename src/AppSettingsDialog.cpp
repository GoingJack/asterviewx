#include "AppSettingsDialog.h"

#include "AppStartup.h"
#include "ScreenRecordCheckBox.h"

#include <QAction>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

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
  void setSequence(const QKeySequence& sequence) {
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
    switch (event->key()) {
      case Qt::Key_Control:
      case Qt::Key_Shift:
      case Qt::Key_Meta:
      case Qt::Key_Alt:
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
        setSequence(QKeySequence(event->key() | int(event->modifiers())));
    }
  }

 private:
  void chooseKeys();
  QKeySequence sequence_;
};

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
  root->setSpacing(12);
  root->setSizeConstraint(QLayout::SetFixedSize);
  root->addStrut(444);

  auto label = [this](const QString& text, const char* name) {
    auto* result = new QLabel(text, this);
    result->setObjectName(name);
    return result;
  };
  auto hint = [&](const QString& text) {
    auto* result = label(text, "hint");
    result->setWordWrap(true);
    root->addWidget(result);
  };
  root->addWidget(label(tr("Keyboard shortcuts"), "sectionTitle"));
  hint(tr("Click a field and press a shortcut. Global shortcuts also work in other apps."));

  auto* grid = new QGridLayout;
  grid->setHorizontalSpacing(16);
  grid->setVerticalSpacing(12);
  grid->setColumnStretch(2, 1);
  auto row = [&](int index, const QString& name, const QString& icon, const QString& prefix,
                 ShortcutEdit*& editor, QCheckBox*& global) {
    auto* glyph = new QLabel(this);
    glyph->setPixmap(QIcon(":/player-icons/" + icon + ".svg").pixmap(18, 18));
    grid->addWidget(glyph, index, 0);
    auto* text = new QLabel(name, this);
    editor = new ShortcutEdit(this);
    editor->setAccessibleName(name);
    editor->setObjectName(prefix + "Key");
    editor->setMinimumWidth(178);
    text->setBuddy(editor);
    global = new ScreenRecordCheckBox(tr("Global"), this);
    global->setAccessibleName(tr("Global shortcut for %1").arg(name));
    global->setObjectName(prefix + "Global");
    grid->addWidget(text, index, 1);
    grid->addWidget(editor, index, 2);
    grid->addWidget(global, index, 3);
  };
  row(0, tr("Screenshot"), "capture", "screenshot", screenshot_, screenshotGlobal_);
  row(1, tr("Record screen"), "record", "recording", recording_, recordingGlobal_);
  root->addLayout(grid);
  hint(tr("The recording shortcut opens setup. Press it again while recording to stop and save."));
  warning_ = label({}, "settingsWarning");
  warning_->setTextFormat(Qt::PlainText);
  warning_->setWordWrap(true);
  root->addWidget(warning_);

  auto* rule = new QFrame(this);
  rule->setFixedHeight(1);
  rule->setObjectName("rule");
  root->addWidget(rule);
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

  auto* actions = new QDialogButtonBox(this);
  auto* reset = new QPushButton(tr("Restore defaults"), actions);
  reset->setObjectName("resetSettings");
  actions->addButton(reset, QDialogButtonBox::ResetRole);
  actions->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
  auto* save = new QPushButton(tr("Save"), actions);
  save->setObjectName("confirm");
  actions->addButton(save, QDialogButtonBox::AcceptRole);
  save->setDefault(true);
  root->addSpacing(4);
  root->addWidget(actions);

  fill(settings_->values());
  connect(reset, &QPushButton::clicked, this, [this] { fill({}); });
  connect(actions, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(actions, &QDialogButtonBox::accepted, this, [this] {
    const QString error = settings_->save(editedValues());
    if (error.isEmpty()) {
      accept();
      return;
    }
    warning_->setText(error);
    warning_->show();
  });
  for (auto* field : {screenshot_, recording_})
    connect(field, &QLineEdit::textChanged, this, &AppSettingsDialog::check);
  for (auto* box : {screenshotGlobal_, recordingGlobal_})
    connect(box, &QCheckBox::toggled, this, &AppSettingsDialog::check);
  // Native registrations can consume the key before the focused editor gets
  // a key press. Forward just those two registered chords to the active field.
  connect(settings_, &AppSettings::screenshotRequested, this,
          [this] { captureRegisteredKey(settings_->values().screenshot.key); });
  connect(settings_, &AppSettings::recordingRequested, this,
          [this] { captureRegisteredKey(settings_->values().recording.key); });
  styleSettingsTitleBar(this);
}

void AppSettingsDialog::captureRegisteredKey(const QKeySequence& key) {
  for (auto* editor : {screenshot_, recording_}) {
    if (editor->hasFocus()) editor->setSequence(key);
  }
}

AppSettings::Preferences AppSettingsDialog::editedValues() const {
  return {{screenshot_->sequence(), screenshotGlobal_->isChecked()},
          {recording_->sequence(), recordingGlobal_->isChecked()}, closeToTray_->isChecked()};
}

void AppSettingsDialog::fill(const AppSettings::Preferences& values) {
  screenshot_->setSequence(values.screenshot.key);
  recording_->setSequence(values.recording.key);
  screenshotGlobal_->setChecked(values.screenshot.global);
  recordingGlobal_->setChecked(values.recording.global);
  closeToTray_->setChecked(values.closeToTray);
  check();
}

void AppSettingsDialog::check() {
  const auto error = settings_->check(editedValues());
  warning_->setText(error);
  warning_->setVisible(!error.isEmpty());
}
