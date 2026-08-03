#pragma once

#include <QWidget>

class QPropertyAnimation;

// A small, self-drawn radio button matching the recording
// format control: a 16px circle, 8px inner dot, and 100ms state transition.
class ScreenRecordRadioButton final : public QWidget {
  Q_OBJECT
  Q_PROPERTY(qreal indicatorRadius READ indicatorRadius WRITE setIndicatorRadius)
  Q_PROPERTY(qreal checkedProgress READ checkedProgress WRITE setCheckedProgress)

 public:
  explicit ScreenRecordRadioButton(const QString& text, QWidget* parent = nullptr);

  bool isChecked() const;
  void setChecked(bool checked, bool animated = false);
  QString text() const;

 signals:
  void clicked();
  void toggled(bool checked);

 protected:
  void paintEvent(QPaintEvent* event) override;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  void enterEvent(QEnterEvent* event) override;
#else
  void enterEvent(QEvent* event) override;
#endif
  void leaveEvent(QEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  QSize sizeHint() const override;

 private:
  qreal indicatorRadius() const;
  void setIndicatorRadius(qreal radius);
  qreal checkedProgress() const;
  void setCheckedProgress(qreal progress);

  QString text_;
  bool checked_ = false;
  bool hovered_ = false;
  qreal indicatorRadius_ = 0.0;
  qreal checkedProgress_ = 0.0;
  QPropertyAnimation* transition_ = nullptr;
};
