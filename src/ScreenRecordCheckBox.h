#pragma once

#include <QWidget>

// Compact self-drawn checkbox for the recording settings popover. It avoids
// platform QStyle differences and uses a 16px indicator.
class ScreenRecordCheckBox final : public QWidget {
  Q_OBJECT

 public:
  explicit ScreenRecordCheckBox(const QString& text, QWidget* parent = nullptr);

  bool isChecked() const;
  void setChecked(bool checked);

 signals:
  void clicked(bool checked);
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
  QString text_;
  bool checked_ = false;
  bool hovered_ = false;
};
