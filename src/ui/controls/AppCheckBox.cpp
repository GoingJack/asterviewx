#include "AppCheckBox.h"

AppCheckBox::AppCheckBox(const QString& text, QWidget* parent)
    : QCheckBox(text, parent) {
  setCursor(Qt::PointingHandCursor);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

bool AppCheckBox::hitButton(const QPoint& position) const {
  return rect().contains(position);
}
