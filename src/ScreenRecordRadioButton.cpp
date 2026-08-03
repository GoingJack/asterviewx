#include "ScreenRecordRadioButton.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>

namespace {
constexpr int kIndicatorSize = 16;
constexpr int kInnerDiameter = 8;
constexpr int kTextGap = 8;
constexpr int kAnimationMs = 100;
}

ScreenRecordRadioButton::ScreenRecordRadioButton(const QString& text, QWidget* parent)
    : QWidget(parent), text_(text) {
  setFixedHeight(20);
  setCursor(Qt::PointingHandCursor);
  setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  transition_ = new QPropertyAnimation(this, "checkedProgress", this);
  transition_->setDuration(kAnimationMs);
  transition_->setEasingCurve(QEasingCurve::InOutCubic);
}

bool ScreenRecordRadioButton::isChecked() const { return checked_; }
QString ScreenRecordRadioButton::text() const { return text_; }

void ScreenRecordRadioButton::setChecked(bool checked, bool animated) {
  if (checked_ == checked && (!animated || transition_->state() == QAbstractAnimation::Running)) return;
  checked_ = checked;
  const qreal target = checked ? 1.0 : 0.0;
  if (animated) {
    transition_->stop();
    transition_->setStartValue(checkedProgress_);
    transition_->setEndValue(target);
    transition_->start();
  } else {
    checkedProgress_ = target;
    indicatorRadius_ = checked ? kInnerDiameter / 2.0 : 0.0;
    update();
  }
  emit toggled(checked_);
}

void ScreenRecordRadioButton::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QPointF center(8, height() / 2.0);
  const bool enabled = isEnabled();
  const QColor blue = hovered_ ? QColor("#6680ff") : QColor("#5b73ff");
  const QColor fill = enabled ? QColor("#ffffff") : QColor("#f3f4f6");
  const QColor border = hovered_ ? QColor("#8fa0ff") : QColor("#cfd5e1");
  const QColor disabledBlue("#aeb9ef");

  // This follows CommonRadioButtonIndicator: as it checks, the 1px border
  // fades away, the blue circle fills the 16px indicator, then the 8px white
  // center grows in. It deliberately does not use QStyle's platform radio.
  const qreal progress = checkedProgress_;
  const QColor outer = progress > 0.0 ? (enabled ? blue : disabledBlue) : fill;
  painter.setPen(Qt::NoPen);
  painter.setBrush(outer);
  painter.drawEllipse(center, kIndicatorSize / 2.0, kIndicatorSize / 2.0);
  if (progress < 1.0) {
    QColor fadingBorder = border;
    fadingBorder.setAlphaF((1.0 - progress) * (enabled ? 1.0 : 0.5));
    painter.setBrush(fadingBorder);
    painter.drawEllipse(center, kIndicatorSize / 2.0, kIndicatorSize / 2.0);
    painter.setBrush(outer);
    painter.drawEllipse(center, kIndicatorSize / 2.0 - 1.0, kIndicatorSize / 2.0 - 1.0);
  }
  if (indicatorRadius_ > 0.0) {
    painter.setBrush(Qt::white);
    painter.drawEllipse(center, indicatorRadius_, indicatorRadius_);
  }
  painter.setPen(isEnabled() ? QColor("#242833") : QColor("#a8aeba"));
  painter.setFont(font());
  painter.drawText(QRect(kIndicatorSize + kTextGap, 0,
                         width() - kIndicatorSize - kTextGap, height()),
                   Qt::AlignVCenter | Qt::AlignLeft, text_);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void ScreenRecordRadioButton::enterEvent(QEnterEvent* event) { hovered_ = true; update(); QWidget::enterEvent(event); }
#else
void ScreenRecordRadioButton::enterEvent(QEvent* event) { hovered_ = true; update(); QWidget::enterEvent(event); }
#endif
void ScreenRecordRadioButton::leaveEvent(QEvent* event) { hovered_ = false; update(); QWidget::leaveEvent(event); }
void ScreenRecordRadioButton::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && rect().contains(event->pos()) && isEnabled()) emit clicked();
  QWidget::mouseReleaseEvent(event);
}
QSize ScreenRecordRadioButton::sizeHint() const {
  return {kIndicatorSize + kTextGap + fontMetrics().horizontalAdvance(text_), 20};
}
qreal ScreenRecordRadioButton::indicatorRadius() const { return indicatorRadius_; }
void ScreenRecordRadioButton::setIndicatorRadius(qreal radius) { indicatorRadius_ = radius; update(); }
qreal ScreenRecordRadioButton::checkedProgress() const { return checkedProgress_; }
void ScreenRecordRadioButton::setCheckedProgress(qreal progress) {
  checkedProgress_ = progress;
  indicatorRadius_ = (kInnerDiameter / 2.0) * progress;
  update();
}
