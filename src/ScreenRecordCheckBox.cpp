#include "ScreenRecordCheckBox.h"

ScreenRecordCheckBox::ScreenRecordCheckBox(const QString& text, QWidget* parent)
    : QCheckBox(text, parent) {
  setCursor(Qt::PointingHandCursor);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

bool ScreenRecordCheckBox::hitButton(const QPoint& position) const {
  return rect().contains(position);
}
