#pragma once

#include "ui/window/CommonWindow.h"
#include "capture/source/ScreenRecordOptions.h"

class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class AppRadioButton;
class AppCheckBox;

class ScreenRecordSetupDialog final : public CommonDialog {
  Q_OBJECT

 public:
  explicit ScreenRecordSetupDialog(QWidget* parent = nullptr);
  ScreenRecordOptions options() const;

 signals:
  void recordingConfigured(const ScreenRecordOptions& options);

 private:
  void showSettings();
  void updateFormat();

  AppRadioButton* mp4_ = nullptr;
  AppRadioButton* gif_ = nullptr;
  QPushButton* area_ = nullptr;
  QPushButton* fullScreen_ = nullptr;
  QPushButton* settings_ = nullptr;
  QPushButton* confirm_ = nullptr;
  QWidget* settingsPopup_ = nullptr;
  QFrame* settingsPanel_ = nullptr;
  QLabel* formatHint_ = nullptr;
  QLineEdit* directory_ = nullptr;
  QWidget* soundOptions_ = nullptr;
  QWidget* frameRates_ = nullptr;
  AppCheckBox* systemAudio_ = nullptr;
  AppCheckBox* microphone_ = nullptr;
  AppCheckBox* cursor_ = nullptr;
  AppCheckBox* hideWindow_ = nullptr;
  AppCheckBox* countdown_ = nullptr;
  AppRadioButton* fps30_ = nullptr;
  AppRadioButton* fps60_ = nullptr;
};
