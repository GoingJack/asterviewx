#pragma once

#include "AppSettings.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class ShortcutEdit;

class AppSettingsDialog final : public QDialog {
  Q_OBJECT

 public:
  AppSettingsDialog(AppSettings* settings, bool trayAvailable, QWidget* parent = nullptr);
  bool restartRequested() const { return restartRequested_; }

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
  void updateRestartOption();
  void saveSettings(bool restart);
  void check();

  AppSettings* settings_;
  ShortcutEdit* screenshot_ = nullptr;
  ShortcutEdit* recording_ = nullptr;
  QCheckBox* closeToTray_;
  QLabel* warning_;
  QButtonGroup* languages_;
#ifdef Q_OS_WIN
  QComboBox* ocrEngine_;
#endif
  QLabel* restartHint_;
  QPushButton* restart_;
  bool restartRequested_ = false;
};
