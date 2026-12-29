#pragma once

#include "clipboard/ClipboardOptions.h"
#include "ocr/OcrEngine.h"
#include "capture/screenshot/ScreenshotSize.h"

#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QSharedPointer>

class GlobalShortcut;
class QShortcut;
class QWidget;

class AppSettings final : public QObject {
  Q_OBJECT

 public:
  enum class Language { System, SimplifiedChinese, English };
  static Language savedLanguage();
  static Language resolveLanguage(Language preference);
  static Language activeLanguage();
  static Ocr::Engine savedOcrEngine();

  struct Preferences {
    QKeySequence screenshot{QStringLiteral("Ctrl+Shift+A")};
    ScreenshotUnit screenshotUnit = ScreenshotUnit::Points;
    QKeySequence recording{QStringLiteral("Ctrl+Shift+R")};
    bool closeToTray = true;
    bool autoPlay = true;
    bool nativeRenderer = false;
    bool showFps = true;
    bool showVideoInfo = false;
    Language language = Language::System;
    Ocr::Engine ocrEngine = Ocr::Engine::Automatic;
    QKeySequence clipboardKey{QStringLiteral("Ctrl+Alt+V")};
    // Start recording at app startup. A recorder itself stays idle until configured.
    ClipboardOptions clipboard{/*enabled=*/true};
    bool clipboardPopup = false;
  };

  explicit AppSettings(QWidget* window);
  const Preferences& values() const { return values_; }
  QString startupWarning() const { return startupWarning_; }
  bool registered(const QKeySequence& key) const { return registrations_.contains(key); }
  QString check(const Preferences& values);
  QString save(const Preferences& values);

 signals:
  void screenshotRequested();
  void recordingRequested();
  void clipboardRequested();
  void preferencesSaved();
  void ocrEngineChanged();

 private:
  enum class Mode { Startup, Check, Save };
  QString configure(Preferences values, Mode mode);
  void trigger(const QKeySequence& key);

  Preferences values_;
  QString startupWarning_;
  QShortcut* screenshot_;
  QShortcut* recording_;
  QShortcut* clipboard_;
  QHash<QKeySequence, QSharedPointer<GlobalShortcut>> registrations_;
};
