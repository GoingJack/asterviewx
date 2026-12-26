#pragma once

#include "ScreenRecordOptions.h"

#include <QDialog>

class QButtonGroup;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QShowEvent;
class ScreenRecordRadioButton;
class ScreenRecordCheckBox;

class ScreenRecordSetupDialog final : public QDialog {
  Q_OBJECT

 public:
  explicit ScreenRecordSetupDialog(QWidget* parent = nullptr);
  ScreenRecordOptions options() const;

 protected:
  void showEvent(QShowEvent* event) override;

 signals:
  void recordingConfigured(const ScreenRecordOptions& options);

 private:
  void showSettings();
  void updateFormat();

  ScreenRecordRadioButton* mp4_ = nullptr;
  ScreenRecordRadioButton* gif_ = nullptr;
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
  ScreenRecordCheckBox* systemAudio_ = nullptr;
  ScreenRecordCheckBox* microphone_ = nullptr;
  ScreenRecordCheckBox* cursor_ = nullptr;
  ScreenRecordCheckBox* hideWindow_ = nullptr;
  ScreenRecordCheckBox* countdown_ = nullptr;
  ScreenRecordRadioButton* fps30_ = nullptr;
  ScreenRecordRadioButton* fps60_ = nullptr;
};
