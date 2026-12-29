#pragma once

#include <QString>

class QLineEdit;
class QPushButton;
class QWidget;

namespace AppControls {
// Callers own object names, layout, focus policy and shortcut handling.
void setHint(QPushButton* button, const QString& label);
QPushButton* iconButton(QWidget* parent, const QString& icon, const QString& label,
                        int iconSize = 0);
QLineEdit* searchEdit(QWidget* parent, const QString& placeholder,
                      const QString& accessibleName = {});
}  // namespace AppControls
