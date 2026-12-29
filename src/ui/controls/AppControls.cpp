#include "AppControls.h"

#include "ui/AppIcons.h"

#include <QLineEdit>
#include <QPushButton>

namespace AppControls {
void setHint(QPushButton* button, const QString& label) {
  button->setAccessibleName(label);
  button->setToolTip(label);
}

QPushButton* iconButton(QWidget* parent, const QString& icon, const QString& label, int iconSize) {
  auto* button = new QPushButton(parent);
  if (!icon.isEmpty()) button->setIcon(AppIcons::get(icon));
  if (iconSize > 0) button->setIconSize({iconSize, iconSize});
  setHint(button, label);
  return button;
}

QLineEdit* searchEdit(QWidget* parent, const QString& placeholder, const QString& accessibleName) {
  auto* edit = new QLineEdit(parent);
  edit->setPlaceholderText(placeholder);
  edit->setAccessibleName(accessibleName.isEmpty() ? placeholder : accessibleName);
  edit->setClearButtonEnabled(true);
  edit->addAction(AppIcons::get("search"), QLineEdit::LeadingPosition);
  return edit;
}
}  // namespace AppControls
