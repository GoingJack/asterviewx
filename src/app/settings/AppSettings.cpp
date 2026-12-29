#include "AppSettings.h"

#include "platform/GlobalShortcut.h"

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
    : QObject(window), screenshot_(new QShortcut(window)), recording_(new QShortcut(window)),
      clipboard_(new QShortcut(window)) {
  for (auto* local : {screenshot_, recording_, clipboard_}) {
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
  if (settings.value("screenshot/sizeUnit").toString() == "px")
    saved.screenshotUnit = ScreenshotUnit::Pixels;
  load("screenRecord/key", saved.recording);
  load("clipboard/key", saved.clipboardKey);
  saved.clipboardPopup = settings.value("clipboard/popup", false).toBool();
  auto& history = saved.clipboard;
  history.enabled = settings.value("clipboard/enabled", history.enabled).toBool();
  history.persistent = settings.value("clipboard/persistent", false).toBool();
  history.directPaste = settings.value("clipboard/directPaste", false).toBool();
  history.deduplicate = settings.value("clipboard/deduplicate", true).toBool();
  history.limit = settings.value("clipboard/limit", history.limit).toInt();
  history.imageMiB = settings.value("clipboard/imageMiB", history.imageMiB).toInt();
  history.days = settings.value("clipboard/days", history.days).toInt();
  saved.closeToTray = settings.value("application/closeToTray", saved.closeToTray).toBool();
  saved.autoPlay = settings.value("player/autoPlay", saved.autoPlay).toBool();
  saved.nativeRenderer = settings.value("player/nativeRenderer", saved.nativeRenderer).toBool();
  saved.showFps = settings.value("player/showFps", saved.showFps).toBool();
  saved.showVideoInfo = settings.value("player/showVideoInfo", saved.showVideoInfo).toBool();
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
  else if (key == values_.clipboardKey)
    emit clipboardRequested();
}

QString AppSettings::check(const Preferences& values) { return configure(values, Mode::Check); }
QString AppSettings::save(const Preferences& values) { return configure(values, Mode::Save); }

QString AppSettings::configure(Preferences values, Mode mode) {
  QStringList warnings;
  auto& history = values.clipboard;
  history.limit = qBound(1, history.limit, 500);
  history.imageMiB = qBound(1, history.imageMiB, 512);
  history.days = qBound(1, history.days, 365);
  if (!history.enabled) history.persistent = history.directPaste = false;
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
    if (invalid(values.clipboardKey) || values.clipboardKey == values.screenshot ||
        values.clipboardKey == values.recording) {
      for (const auto& key : {defaults.clipboardKey, defaults.screenshot, defaults.recording}) {
        if (key != values.screenshot && key != values.recording) {
          values.clipboardKey = key;
          break;
        }
      }
      warnings << tr("Clipboard shortcut set to %1.").arg(displayKey(values.clipboardKey));
    }
  }
  if (values.screenshot == values.recording)
    return tr("Choose different shortcuts for screenshots and recording.");
  if (values.clipboardKey == values.screenshot || values.clipboardKey == values.recording)
    return tr("Choose a different shortcut for clipboard history.");

  // Stage all keys together. Reusing by key also allows a direct swap. A failed
  // attempt or a live check drops only newly acquired registrations.
  decltype(registrations_) next;
  const bool engineChanged = values.ocrEngine != values_.ocrEngine;
  struct Binding { QString name; QKeySequence key, previous; };
  const Binding bindings[] = {{tr("Screenshot"), values.screenshot, values_.screenshot},
                              {tr("Recording"), values.recording, values_.recording},
                              {tr("Clipboard history"), values.clipboardKey, values_.clipboardKey}};
  for (const auto& [name, key, previous] : bindings) {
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
        // A shortcut already using a local fallback must never prevent saving
        // privacy preferences. Still reject a newly assigned occupied chord.
        if (mode != Mode::Startup && key != previous)
          return reason + " " + tr("Choose another shortcut or release it in the other app.");
        warnings << reason + " " + tr("It works in AsterViewX only.");
        continue;
      }
      connect(registration.data(), &GlobalShortcut::triggered, this,
              [this, chord = key] { trigger(chord); });
    }
    next.insert(key, registration);
  }
  if (mode == Mode::Check) return {};
  if (mode == Mode::Save) {
    QSettings settings;
    settings.setValue("screenshot/key", values.screenshot.toString(QKeySequence::PortableText));
    const auto unit = values.screenshotUnit == ScreenshotUnit::Pixels ? "px" : "pt";
    settings.setValue("screenshot/sizeUnit", QString::fromLatin1(unit));
    settings.setValue("screenRecord/key", values.recording.toString(QKeySequence::PortableText));
    settings.setValue("clipboard/key", values.clipboardKey.toString(QKeySequence::PortableText));
    settings.setValue("clipboard/popup", values.clipboardPopup);
    settings.setValue("clipboard/enabled", history.enabled);
    settings.setValue("clipboard/persistent", history.persistent);
    settings.setValue("clipboard/directPaste", history.directPaste);
    settings.setValue("clipboard/deduplicate", history.deduplicate);
    settings.setValue("clipboard/limit", history.limit);
    settings.setValue("clipboard/imageMiB", history.imageMiB);
    settings.setValue("clipboard/days", history.days);
    settings.remove("screenshot/global");
    settings.remove("screenRecord/global");
    settings.setValue("application/closeToTray", values.closeToTray);
    settings.setValue("player/autoPlay", values.autoPlay);
    settings.setValue("player/nativeRenderer", values.nativeRenderer);
    settings.setValue("player/showFps", values.showFps);
    settings.setValue("player/showVideoInfo", values.showVideoInfo);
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
  clipboard_->setKey(values.clipboardKey);
  clipboard_->setEnabled(!registered(values.clipboardKey));
  if (mode == Mode::Save && engineChanged) emit ocrEngineChanged();
  if (mode == Mode::Save) emit preferencesSaved();
  return mode == Mode::Startup ? warnings.join('\n') : QString();
}
