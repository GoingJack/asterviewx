#pragma once

#include "AppSettings.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTabBar;
class ShortcutEdit;

class AppSettingsDialog final : public QDialog {
  Q_OBJECT

 public:
  AppSettingsDialog(AppSettings* settings, bool trayAvailable, QWidget* parent = nullptr);
  bool restartRequested() const { return restartRequested_; }
  void showClipboardSettings();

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
  QButtonGroup* screenshotUnits_;
  ShortcutEdit* recording_ = nullptr;
  QTabBar* tabs_;
  QCheckBox* autoPlay_;
  QButtonGroup* renderer_;
  QCheckBox* showFps_;
  QCheckBox* showVideoInfo_;
  ShortcutEdit* clipboardKey_ = nullptr;
  QButtonGroup* clipboardStyles_;
  QCheckBox* enableHistory_;
  QCheckBox* persistent_;
  QCheckBox* directPaste_;
  QCheckBox* deduplicate_;
  QSpinBox* limit_;
  QSpinBox* imageMiB_;
  QSpinBox* days_;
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
