#include "ScreenRecordRadioButton.h"

#include <QPainter>
#include <QPropertyAnimation>

namespace {
constexpr int kIndicatorSize = 16;
constexpr int kTextGap = 8;
constexpr int kInset = 3;
}

ScreenRecordRadioButton::ScreenRecordRadioButton(const QString& text, QWidget* parent)
    : QRadioButton(text, parent) {
  setCursor(Qt::PointingHandCursor);
  setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  transition_ = new QPropertyAnimation(this, "checkedProgress", this);
  transition_->setDuration(110);
  transition_->setEasingCurve(QEasingCurve::InOutCubic);
  connect(this, &QRadioButton::toggled, this, [this](bool checked) {
    transition_->stop();
    const qreal target = checked ? 1.0 : 0.0;
    if (!isVisible()) {
      setCheckedProgress(target);
      return;
    }
    transition_->setStartValue(checkedProgress_);
    transition_->setEndValue(target);
    transition_->start();
  });
}

void ScreenRecordRadioButton::setCheckedProgress(qreal progress) {
  checkedProgress_ = progress;
  update();
}

QSize ScreenRecordRadioButton::sizeHint() const {
  return {2 * kInset + kIndicatorSize + kTextGap + fontMetrics().horizontalAdvance(text()),
          qMax(30, fontMetrics().height() + 6)};
}

bool ScreenRecordRadioButton::hitButton(const QPoint& position) const {
  return rect().contains(position);
}

void ScreenRecordRadioButton::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QPointF center(kInset + kIndicatorSize / 2.0, height() / 2.0);
  if (hasFocus()) {
    painter.setPen(QPen(QColor("#adbdff"), 1));
    painter.drawEllipse(center, 10.5, 10.5);
  }
  painter.setPen(QPen(underMouse() ? QColor("#aebeff") : QColor("#8994af"), 1.5));
  painter.setBrush(QColor("#10141e"));
  painter.drawEllipse(center, 7.25, 7.25);
  if (checkedProgress_ > 0) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#657eff"));
    painter.drawEllipse(center, 8.0, 8.0);
    painter.setBrush(Qt::white);
    painter.drawEllipse(center, 4.0 * checkedProgress_, 4.0 * checkedProgress_);
  }
  painter.setPen(palette().color(QPalette::WindowText));
  painter.drawText(rect().adjusted(kInset + kIndicatorSize + kTextGap, 0, 0, 0),
                   Qt::AlignVCenter | Qt::AlignLeft, text());
}
