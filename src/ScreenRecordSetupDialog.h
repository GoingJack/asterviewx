#pragma once

#include "ScreenRecordOptions.h"

#include <QDialog>

class QButtonGroup;
class QFrame;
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
  void updateModeStyle();

  ScreenRecordRadioButton* mp4_ = nullptr;
  ScreenRecordRadioButton* gif_ = nullptr;
  QPushButton* area_ = nullptr;
  QPushButton* fullScreen_ = nullptr;
  QPushButton* settings_ = nullptr;
  QPushButton* confirm_ = nullptr;
  QWidget* settingsPopup_ = nullptr;
  QFrame* settingsPanel_ = nullptr;
  ScreenRecordCheckBox* cursor_ = nullptr;
  ScreenRecordCheckBox* hideWindow_ = nullptr;
  ScreenRecordCheckBox* countdown_ = nullptr;
  ScreenRecordRadioButton* fps30_ = nullptr;
  ScreenRecordRadioButton* fps60_ = nullptr;
};
