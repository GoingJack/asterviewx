#include "ScreenRecordCheckBox.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>

namespace { constexpr int kBox = 16; constexpr int kGap = 8; }

ScreenRecordCheckBox::ScreenRecordCheckBox(const QString& text, QWidget* parent)
    : QWidget(parent), text_(text) {
  setFixedHeight(36);
  setCursor(Qt::PointingHandCursor);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}
bool ScreenRecordCheckBox::isChecked() const { return checked_; }
void ScreenRecordCheckBox::setChecked(bool checked) {
  if (checked_ == checked) return;
  checked_ = checked; update(); emit toggled(checked_);
}
void ScreenRecordCheckBox::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing, true);
  const QRectF box(0, 10, kBox, kBox);
  if (checked_) {
    p.setPen(Qt::NoPen); p.setBrush(hovered_ ? QColor("#6680ff") : QColor("#5b73ff"));
    p.drawRoundedRect(box, 4, 4);
    p.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(3.4, 18), QPointF(7, 21.5));
    p.drawLine(QPointF(7, 21.5), QPointF(13, 14.5));
  } else {
    p.setPen(QPen(hovered_ ? QColor("#95a4ff") : QColor("#cfd5e1"), 1));
    p.setBrush(Qt::white); p.drawRoundedRect(box.adjusted(.5, .5, -.5, -.5), 4, 4);
  }
  p.setPen(isEnabled() ? QColor("#242833") : QColor("#a8aeba"));
  p.drawText(QRect(kBox + kGap, 0, width() - kBox - kGap, height()), Qt::AlignVCenter, text_);
}
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void ScreenRecordCheckBox::enterEvent(QEnterEvent* e) { hovered_ = true; update(); QWidget::enterEvent(e); }
#else
void ScreenRecordCheckBox::enterEvent(QEvent* e) { hovered_ = true; update(); QWidget::enterEvent(e); }
#endif
void ScreenRecordCheckBox::leaveEvent(QEvent* e) { hovered_ = false; update(); QWidget::leaveEvent(e); }
void ScreenRecordCheckBox::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() == Qt::LeftButton && rect().contains(e->pos()) && isEnabled()) {
    setChecked(!checked_); emit clicked(checked_);
  }
  QWidget::mouseReleaseEvent(e);
}
QSize ScreenRecordCheckBox::sizeHint() const { return {kBox + kGap + fontMetrics().horizontalAdvance(text_), 36}; }
