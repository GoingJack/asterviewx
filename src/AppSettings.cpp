#include "AppSettings.h"

#include "GlobalShortcut.h"

#include <QSettings>
#include <QShortcut>
#include <QStringList>
#include <QWidget>

namespace {
bool reserved(const QKeySequence& key) {
  for (const auto standard : {QKeySequence::Open, QKeySequence::Find, QKeySequence::Save,
                              QKeySequence::SaveAs, QKeySequence::Copy, QKeySequence::Cut,
                              QKeySequence::Paste, QKeySequence::SelectAll, QKeySequence::Undo,
                              QKeySequence::Redo, QKeySequence::Quit, QKeySequence::Close}) {
    if (QKeySequence::keyBindings(standard).contains(key)) return true;
  }
  // Include the screenshot editor and the recording overlay's emergency controls.
  for (const auto* text : {"F10", "F11", "F12", "Alt+F4", "Ctrl+T", "Ctrl+Shift+Z",
                           "Ctrl+Alt+Shift+P", "Ctrl+Alt+Shift+X"}) {
    if (key == QKeySequence(text)) return true;
  }
  return false;
}

QString displayKey(const QKeySequence& key) {
  return key.toString(QKeySequence::NativeText);
}
}  // namespace

AppSettings::AppSettings(QWidget* window)
    : QObject(window), screenshot_(new QShortcut(window)), recording_(new QShortcut(window)) {
  for (auto* local : {screenshot_, recording_}) {
    local->setContext(Qt::ApplicationShortcut);
    local->setAutoRepeat(false);
    connect(local, &QShortcut::activated, this, [this, local] { trigger(local->key()); });
  }
  QSettings settings;
  Preferences saved;
  auto load = [&](const QString& prefix, Binding& binding) {
    binding.key = QKeySequence::fromString(
        settings.value(prefix + "/key", binding.key.toString(QKeySequence::PortableText)).toString(),
        QKeySequence::PortableText);
    binding.global = settings.value(prefix + "/global", false).toBool();
  };
  load("screenshot", saved.screenshot);
  load("screenRecord", saved.recording);
  saved.closeToTray = settings.value("application/closeToTray", false).toBool();
  startupWarning_ = configure(saved, Mode::Startup);
}

void AppSettings::trigger(const QKeySequence& key) {
  if (key == values_.screenshot.key)
    emit screenshotRequested();
  else if (key == values_.recording.key)
    emit recordingRequested();
}

QString AppSettings::check(const Preferences& values) { return configure(values, Mode::Check); }
QString AppSettings::save(const Preferences& values) { return configure(values, Mode::Save); }

QString AppSettings::configure(Preferences values, Mode mode) {
  QStringList warnings;
  const auto invalid = [&](const Binding& binding) {
    return !GlobalShortcut::supported(binding.key) || reserved(binding.key);
  };
  if (mode == Mode::Startup) {
    const Preferences defaults;
    if (invalid(values.screenshot)) {
      values.screenshot = defaults.screenshot;
      warnings << tr("Screenshot shortcut reset to %1.").arg(displayKey(values.screenshot.key));
    }
    if (invalid(values.recording) || values.recording.key == values.screenshot.key) {
      // A previously configured screenshot shortcut can use the new recording default.
      values.recording = values.screenshot.key == defaults.recording.key ? defaults.screenshot
                                                                        : defaults.recording;
      warnings << tr("Recording shortcut set to %1.").arg(displayKey(values.recording.key));
    }
  }
  if (values.screenshot.key == values.recording.key)
    return tr("Choose different shortcuts for screenshots and recording.");

  // Stage both keys together. Reusing by key also allows a direct swap. A failed
  // attempt or a live check drops only newly acquired registrations.
  decltype(registrations_) next;
  for (const auto* binding : {&values.screenshot, &values.recording}) {
    const QString name = binding == &values.screenshot ? tr("Screenshot") : tr("Recording");
    const auto& key = binding->key;
    if (!GlobalShortcut::supported(key))
      return tr("%1 needs a function key or a modifier with a letter or number.").arg(name);
    if (reserved(key))
      return tr("%1 is reserved for another command. Choose a different shortcut.").arg(displayKey(key));
    if (!binding->global) continue;
    auto registration = registrations_.value(key);
    if (!registration) {
      registration = QSharedPointer<GlobalShortcut>::create();
      bool occupied = false;
      if (!registration->setSequence(key, &occupied)) {
        const auto reason = (occupied ? tr("%1 shortcut %2 is already in use.")
                                      : tr("The system cannot register %1 shortcut %2."))
                                .arg(name, displayKey(key));
        if (mode != Mode::Startup)
          return reason + " " + tr("Change the shortcut or turn off Global.");
        warnings << reason + " " + tr("It works in AsterViewX only.");
        continue;
      }
      connect(registration.data(), &GlobalShortcut::triggered, this, [this, key] { trigger(key); });
    }
    next.insert(key, registration);
  }
  if (mode == Mode::Check) return {};
  if (mode == Mode::Save) {
    QSettings settings;
    auto write = [&](const QString& prefix, const Binding& binding) {
      settings.setValue(prefix + "/key", binding.key.toString(QKeySequence::PortableText));
      settings.setValue(prefix + "/global", binding.global);
    };
    write("screenshot", values.screenshot);
    write("screenRecord", values.recording);
    settings.setValue("application/closeToTray", values.closeToTray);
    settings.sync();
    if (settings.status() != QSettings::NoError)
      return tr("Could not save settings. Check your profile permissions.");
    startupWarning_.clear();
  }
  values_ = values;
  registrations_.swap(next);
  screenshot_->setKey(values.screenshot.key);
  screenshot_->setEnabled(!registered(values.screenshot.key));
  recording_->setKey(values.recording.key);
  recording_->setEnabled(!registered(values.recording.key));
  return warnings.join('\n');
}
