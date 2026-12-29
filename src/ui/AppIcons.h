#pragma once

#include <QIcon>
#include <QString>

namespace AppIcons {
void initialize();
// SVG names are shared by actions, buttons and custom item painters.
QIcon get(const QString& name);
}  // namespace AppIcons
