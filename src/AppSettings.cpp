#include "AppSettings.h"

#include "GlobalShortcut.h"

#include <QLocale>
#include <QSettings>
#include <QShortcut>
#include <QStringList>
#include <QWidget>

namespace {
constexpr auto languageKey = "application/language";
constexpr auto ocrEngineKey = "ocr/engine";

QString engineCode(Ocr::Engine engine) {
  switch (engine) {
    case Ocr::Engine::Windows: return QStringLiteral("windows");
    case Ocr::Engine::Tesseract: return QStringLiteral("tesseract");
    default: return QStringLiteral("auto");
  }
}

QString languageCode(AppSettings::Language language) {
  switch (language) {
    case AppSettings::Language::SimplifiedChinese: return QStringLiteral("zh_CN");
    case AppSettings::Language::English: return QStringLiteral("en");
    default: return QStringLiteral("system");
  }
}

bool reserved(const QKeySequence& key) {
  for (const auto standard : {QKeySequence::New, QKeySequence::Open, QKeySequence::Find, QKeySequence::Save,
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

AppSettings::Language AppSettings::savedLanguage() {
  const auto code = QSettings().value(languageKey).toString();
  for (const auto language : {Language::English, Language::SimplifiedChinese})
    if (code == languageCode(language)) return language;
  return Language::System;
}

Ocr::Engine AppSettings::savedOcrEngine() {
  const auto code = QSettings().value(ocrEngineKey).toString();
  for (const auto engine : {Ocr::Engine::Windows, Ocr::Engine::Tesseract})
    if (code == engineCode(engine)) return engine;
  return Ocr::Engine::Automatic;
}

AppSettings::Language AppSettings::resolveLanguage(Language preference) {
#ifdef ASTER_TRANSLATIONS
  if (preference != Language::System) return preference;
  if (QLocale::system().language() == QLocale::Chinese) return Language::SimplifiedChinese;
#else
  Q_UNUSED(preference)
#endif
  return Language::English;
}

AppSettings::Language AppSettings::activeLanguage() {
  // Read once at startup. Saving a preference never partially retranslates live widgets.
  static const auto language = resolveLanguage(savedLanguage());
  return language;
}

AppSettings::AppSettings(QWidget* window)
    : QObject(window), screenshot_(new QShortcut(window)), recording_(new QShortcut(window)) {
  for (auto* local : {screenshot_, recording_}) {
    local->setContext(Qt::ApplicationShortcut);
    local->setAutoRepeat(false);
    connect(local, &QShortcut::activated, this, [this, local] { trigger(local->key()); });
  }
  QSettings settings;
  Preferences saved;
  // Keep custom combinations from earlier profiles. The old per-action
  // opt-in flags no longer affect registration.
  auto load = [&](const QString& path, QKeySequence& key) {
    key = QKeySequence::fromString(
        settings.value(path, key.toString(QKeySequence::PortableText)).toString(),
        QKeySequence::PortableText);
  };
  load("screenshot/key", saved.screenshot);
  load("screenRecord/key", saved.recording);
  saved.closeToTray = settings.value("application/closeToTray", saved.closeToTray).toBool();
  saved.language = savedLanguage();
#ifdef Q_OS_WIN
  saved.ocrEngine = savedOcrEngine();
#endif
  startupWarning_ = configure(saved, Mode::Startup);
}

void AppSettings::trigger(const QKeySequence& key) {
  if (key == values_.screenshot)
    emit screenshotRequested();
  else if (key == values_.recording)
    emit recordingRequested();
}

QString AppSettings::check(const Preferences& values) { return configure(values, Mode::Check); }
QString AppSettings::save(const Preferences& values) { return configure(values, Mode::Save); }

QString AppSettings::configure(Preferences values, Mode mode) {
  QStringList warnings;
  const auto invalid = [](const QKeySequence& key) {
    return !GlobalShortcut::supported(key) || reserved(key);
  };
  if (mode == Mode::Startup) {
    const Preferences defaults;
    if (invalid(values.screenshot)) {
      values.screenshot = defaults.screenshot;
      warnings << tr("Screenshot shortcut reset to %1.").arg(displayKey(values.screenshot));
    }
    if (invalid(values.recording) || values.recording == values.screenshot) {
      // A previously configured screenshot shortcut can use the new recording default.
      values.recording = values.screenshot == defaults.recording ? defaults.screenshot
                                                                  : defaults.recording;
      warnings << tr("Recording shortcut set to %1.").arg(displayKey(values.recording));
    }
  }
  if (values.screenshot == values.recording)
    return tr("Choose different shortcuts for screenshots and recording.");

  // Stage both keys together. Reusing by key also allows a direct swap. A failed
  // attempt or a live check drops only newly acquired registrations.
  decltype(registrations_) next;
  // A startup conflict may have left a saved shortcut local-only. An unchanged
  // pair must not prevent saving OCR or language preferences.
  const bool engineChanged = values.ocrEngine != values_.ocrEngine;
  const bool keepLocalFallback = mode == Mode::Save && values.screenshot == values_.screenshot &&
                                 values.recording == values_.recording &&
                                 (engineChanged || values.language != values_.language ||
                                  resolveLanguage(values.language) != activeLanguage());
  for (const auto* binding : {&values.screenshot, &values.recording}) {
    const QString name = binding == &values.screenshot ? tr("Screenshot") : tr("Recording");
    const auto& key = *binding;
    if (!GlobalShortcut::supported(key))
      return tr("%1 needs a function key or a modifier with a letter or number.").arg(name);
    if (reserved(key))
      return tr("%1 is reserved for another command. Choose a different shortcut.")
          .arg(displayKey(key));
    auto registration = registrations_.value(key);
    if (!registration) {
      registration = QSharedPointer<GlobalShortcut>::create();
      bool occupied = false;
      if (!registration->setSequence(key, &occupied)) {
        const auto reason = (occupied ? tr("%1 shortcut %2 is already in use.")
                                      : tr("The system cannot register %1 shortcut %2."))
                                .arg(name, displayKey(key));
        if (mode != Mode::Startup && !keepLocalFallback)
          return reason + " " + tr("Choose another shortcut or release it in the other app.");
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
    settings.setValue("screenshot/key", values.screenshot.toString(QKeySequence::PortableText));
    settings.setValue("screenRecord/key", values.recording.toString(QKeySequence::PortableText));
    settings.remove("screenshot/global");
    settings.remove("screenRecord/global");
    settings.setValue("application/closeToTray", values.closeToTray);
    settings.setValue(languageKey, languageCode(values.language));
#ifdef Q_OS_WIN
    settings.setValue(ocrEngineKey, engineCode(values.ocrEngine));
#endif
    settings.sync();
    if (settings.status() != QSettings::NoError)
      return tr("Could not save settings. Check your profile permissions.");
    startupWarning_ = warnings.join('\n');
  }
  values_ = values;
  registrations_.swap(next);
  screenshot_->setKey(values.screenshot);
  screenshot_->setEnabled(!registered(values.screenshot));
  recording_->setKey(values.recording);
  recording_->setEnabled(!registered(values.recording));
  if (mode == Mode::Save && engineChanged) emit ocrEngineChanged();
  return mode == Mode::Startup ? warnings.join('\n') : QString();
}
