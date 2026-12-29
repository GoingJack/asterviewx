#pragma once

#include <QIcon>
#include <QString>

namespace AppIcons {
// SVG names are shared by actions, buttons and custom item painters.
inline QIcon get(const QString& name) {
  return QIcon(QStringLiteral(":/player-icons/") + name + QStringLiteral(".svg"));
}
}  // namespace AppIcons
