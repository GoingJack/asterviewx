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

 private:
  AppSettings::Preferences editedValues() const;
  void fill(const AppSettings::Preferences& values);
  void captureRegisteredKey(const QKeySequence& key);
  void check();

  AppSettings* settings_;
  ShortcutEdit* screenshot_;
  ShortcutEdit* recording_;
  QCheckBox* screenshotGlobal_;
  QCheckBox* recordingGlobal_;
  QCheckBox* closeToTray_;
  QLabel* warning_;
};
