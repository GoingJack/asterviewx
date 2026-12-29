#pragma once

#include <QRect>

class QMenu;
class QSystemTrayIcon;

namespace MenuPosition {
// Windows lets Qt menus use the whole monitor, including the taskbar.
void visibilityChanged(QMenu* menu, const QSystemTrayIcon* tray, bool shown);
QPoint forTray(const QRect& area, const QRect& icon, QSize size);
QPoint forPopup(const QRect& area, QRect menu, const QRect& anchor, const QRect& parent = {});
}  // namespace MenuPosition
