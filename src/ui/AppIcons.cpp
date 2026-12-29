#include "AppIcons.h"

#include <QResource>

// Q_INIT_RESOURCE must resolve the rcc symbol in the global namespace.
static void registerIcons() {
  Q_INIT_RESOURCE(player_icons);
}

namespace AppIcons {
void initialize() {
  static const bool loaded = (registerIcons(), true);
  Q_UNUSED(loaded);
}

QIcon get(const QString& name) {
  initialize();
  return QIcon(QStringLiteral(":/player-icons/") + name + QStringLiteral(".svg"));
}
}  // namespace AppIcons
