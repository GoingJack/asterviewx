#pragma once

#include "AppSettings.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class ShortcutEdit;

class AppSettingsDialog final : public QDialog {
  Q_OBJECT

 public:
  AppSettingsDialog(AppSettings* settings, bool trayAvailable, QWidget* parent = nullptr);

#ifdef Q_OS_WIN
 protected:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#else
  bool nativeEvent(const QByteArray& eventType, void* message, long* result) override;
#endif
#endif

 private:
  AppSettings::Preferences editedValues() const;
  void fill(const AppSettings::Preferences& values);
  void captureRegisteredKey(const QKeySequence& key);
  void check();

  AppSettings* settings_;
  ShortcutEdit* screenshot_ = nullptr;
  ShortcutEdit* recording_ = nullptr;
  QCheckBox* closeToTray_;
  QLabel* warning_;
};
