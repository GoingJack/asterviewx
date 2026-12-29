#include "PlayerSlider.h"

#include <QStyleOptionSlider>
#include <QStylePainter>

namespace {
struct Track {
  int start;
  int span;
};

// The handle center travels inside the styled groove. Both callers use
// QSlider::initStyleOption so the horizontal stylesheet rules apply on macOS.
Track trackFor(const QSlider* slider, const QStyleOptionSlider& option) {
  const QRect groove = slider->style()->subControlRect(
      QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, slider);
  const QRect handle = slider->style()->subControlRect(
      QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, slider);
  const bool horizontal = option.orientation == Qt::Horizontal;
  const int length = horizontal ? handle.width() : handle.height();
  return {(horizontal ? groove.x() : groove.y()) + length / 2,
          (horizontal ? groove.width() : groove.height()) - length};
}
}  // namespace

PlayerSlider::Target PlayerSlider::targetAt(int coordinate) const {
  QStyleOptionSlider option;
  initStyleOption(&option);
  const auto [start, span] = trackFor(this, option);
  if (span <= 0) return {value()};
  const int pixel = qBound(0, coordinate - start, span);
  Target target{QStyle::sliderValueFromPosition(minimum(), maximum(), pixel, span,
                                                option.upsideDown)};
  // Multiple pixels can select the same millisecond on very short clips.
  // Keep the exact fraction until playback advances or the range changes.
  if (orientation() == Qt::Horizontal && qint64(maximum()) - minimum() < span)
    target.fraction = double(option.upsideDown ? span - pixel : pixel) / span;
  return target;
}

int PlayerSlider::valueAt(int coordinate) const {
  return targetAt(coordinate).value;
}

void PlayerSlider::setValueAt(int coordinate) {
  const auto target = targetAt(coordinate);
  setValue(target.value);
  if (pointerFraction_ != target.fraction) {
    pointerFraction_ = target.fraction;
    update();
  }
}

void PlayerSlider::sliderChange(SliderChange change) {
  if (change == SliderValueChange || change == SliderRangeChange) pointerFraction_ = -1;
  QSlider::sliderChange(change);
}

void PlayerSlider::paintEvent(QPaintEvent* event) {
  if (orientation() != Qt::Horizontal || minimum() == maximum())
    return QSlider::paintEvent(event);

  // Qt truncates long millisecond ranges when drawing the handle. Give the
  // style a rounded pixel position, keeping the actual seek time unchanged.
  QStyleOptionSlider option;
  initStyleOption(&option);
  const int span = trackFor(this, option).span;
  if (span <= 0) return QSlider::paintEvent(event);
  const qint64 range = qint64(maximum()) - minimum();
  const qint64 offset = qint64(sliderPosition()) - minimum();
  option.minimum = 0;
  option.maximum = span;
  option.sliderPosition = pointerFraction_ >= 0 ? qRound(pointerFraction_ * span)
                                               : int((offset * span + range / 2) / range);
  option.sliderValue = option.sliderPosition;
  option.subControls = QStyle::SC_SliderGroove | QStyle::SC_SliderHandle;
  if (isSliderDown()) {
    option.activeSubControls = QStyle::SC_SliderHandle;
    option.state |= QStyle::State_Sunken;
  }
  QStylePainter painter(this);
  painter.drawComplexControl(QStyle::CC_Slider, option);
}
