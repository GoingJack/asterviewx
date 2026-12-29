#pragma once

#include <QSlider>

// The timeline and volume control both seek directly to the pointer.
class PlayerSlider final : public QSlider {
 public:
  using QSlider::QSlider;
  int valueAt(int coordinate) const;
  void setValueAt(int coordinate);

 protected:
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
