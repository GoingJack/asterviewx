#pragma once

#include <QRadioButton>

class QPropertyAnimation;

// Keep Qt's radio-group navigation and animate the indicator separately.
class ScreenRecordRadioButton final : public QRadioButton {
  Q_OBJECT
  Q_PROPERTY(qreal checkedProgress READ checkedProgress WRITE setCheckedProgress)

 public:
  explicit ScreenRecordRadioButton(const QString& text, QWidget* parent = nullptr);
  QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  bool hitButton(const QPoint& position) const override;

 private:
  qreal checkedProgress() const { return checkedProgress_; }
  void setCheckedProgress(qreal progress);

  qreal checkedProgress_ = 0.0;
  QPropertyAnimation* transition_ = nullptr;
};
