#pragma once

#include "AppSettings.h"
#include "ui/window/CommonWindow.h"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTabBar;
class ShortcutEdit;

class AppSettingsDialog final : public CommonDialog {
  Q_OBJECT

 public:
  AppSettingsDialog(AppSettings* settings, bool trayAvailable, QWidget* parent = nullptr);
  bool restartRequested() const { return restartRequested_; }
  void showClipboardSettings();

#ifdef Q_OS_WIN
 protected:
  bool nativeEvent(const QByteArray& type, void* message, WindowEventResult* result) override;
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
