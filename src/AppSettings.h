#pragma once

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

  struct Preferences {
    QKeySequence screenshot{QStringLiteral("Ctrl+Shift+A")};
    QKeySequence recording{QStringLiteral("Ctrl+Shift+R")};
    bool closeToTray = true;
    Language language = Language::System;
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

 private:
  enum class Mode { Startup, Check, Save };
  QString configure(Preferences values, Mode mode);
  void trigger(const QKeySequence& key);

  Preferences values_;
  QString startupWarning_;
  QShortcut* screenshot_;
  QShortcut* recording_;
  QHash<QKeySequence, QSharedPointer<GlobalShortcut>> registrations_;
};
