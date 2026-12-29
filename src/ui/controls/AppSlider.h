#pragma once

#include <QSlider>

// A click or drag moves the handle directly to the pointer on either axis.
class AppSlider final : public QSlider {
  Q_OBJECT

 public:
  using QSlider::QSlider;
  int valueAt(int coordinate) const;
  void setValueAt(int coordinate);

 signals:
  void pointerMoved(int coordinate);
  void pointerReleased(int coordinate, bool inside);

 protected:
  bool event(QEvent* event) override;
  void sliderChange(SliderChange change) override;
  void paintEvent(QPaintEvent* event) override;

 private:
  struct Target {
    int value;
    double fraction = -1;
  };
  Target targetAt(int coordinate) const;
  double pointerFraction_ = -1;
};
