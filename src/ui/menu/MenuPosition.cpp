#include "MenuPosition.h"
#include "platform/WindowsMonitor.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCursor>
#include <QMenu>
#include <QScreen>
#include <QSystemTrayIcon>
#include <QWindow>
#include <QtMath>

namespace MenuPosition {
namespace {
QRect workArea(QScreen* screen) {
  // On a simultaneous resolution and DPI change Qt 5 can report native
  // pixels as logical screen dimensions. Read the current monitor's work
  // rectangle and scale offsets only, preserving its virtual desktop origin.
  MONITORINFO info{};
  info.cbSize = sizeof(info);
  if (QGuiApplication::platformName() != QStringLiteral("windows") ||
      !GetMonitorInfoW(monitorForScreen(screen), &info))
    return screen->availableGeometry();
  const auto& work = info.rcWork;
  const auto& display = info.rcMonitor;
  const auto ratio = screen->devicePixelRatio();
  const QPoint origin = screen->geometry().topLeft();
  return QRect(origin + QPoint(qCeil((work.left - display.left) / ratio),
                               qCeil((work.top - display.top) / ratio)),
               origin + QPoint(qFloor((work.right - display.left) / ratio) - 1,
                               qFloor((work.bottom - display.top) / ratio) - 1));
}

QPoint bounded(const QRect& area, const QRect& menu) {
  const int maxX = qMax(area.left(), area.right() + 1 - menu.width());
  const int maxY = qMax(area.top(), area.bottom() + 1 - menu.height());
  return {qBound(area.left(), menu.left(), maxX), qBound(area.top(), menu.top(), maxY)};
}

// On a short display neither side of the click may have enough vertical room.
QPoint beside(const QRect& area, QRect menu, const QRect& anchor) {
  menu.moveTopLeft(bounded(area, menu));
  if (menu.intersects(anchor)) {
    if (anchor.right() + menu.width() <= area.right())
      menu.moveLeft(anchor.right() + 1);
    else if (anchor.left() - menu.width() >= area.left())
      menu.moveRight(anchor.left() - 1);
  }
  return menu.topLeft();
}
}  // namespace

QPoint forTray(const QRect& area, const QRect& icon, QSize size) {
  constexpr int gap = 4;
  QRect bounds = area.adjusted(gap, gap, -gap, -gap);
  if (size.width() > bounds.width() || size.height() > bounds.height()) bounds = area;

  QRect menu(QPoint(), size);
  menu.moveCenter(icon.center());
  if (icon.center().x() < area.left())
    menu.moveLeft(bounds.left());
  else if (icon.center().x() > area.right())
    menu.moveRight(bounds.right());
  else if (icon.center().y() < area.center().y())
    menu.moveTop(icon.bottom() + 1 + gap);
  else
    menu.moveBottom(icon.top() - 1 - gap);
  return beside(bounds, menu, icon);
}

QPoint forPopup(const QRect& area, QRect menu, const QRect& anchor, const QRect& parent) {
  if (!parent.isEmpty()) {
    // A submenu can be owned by the player, e.g. the reusable playback speed
    // menu. Keep it alongside the open menu when switching sides is possible.
    if (menu.right() > area.right() && parent.left() - menu.width() >= area.left())
      menu.moveRight(parent.left() - 1);
    else if (menu.left() < area.left() && parent.right() + menu.width() <= area.right())
      menu.moveLeft(parent.right() + 1);
  } else if (!anchor.isEmpty()) {
    // Prefer opening above the click or button to sliding an action under it.
    const bool covered = menu.intersects(anchor) && (anchor.height() > 1 || anchor.top() > menu.top());
    if (area.contains(menu) && !covered) return menu.topLeft();
    if ((menu.bottom() > area.bottom() || covered) &&
        anchor.top() - menu.height() >= area.top())
      menu.moveBottom(anchor.top() - 1);
    else if ((menu.top() < area.top() || covered) && anchor.bottom() + menu.height() <= area.bottom())
      menu.moveTop(anchor.bottom() + 1);
    if (menu.right() > area.right() && anchor.left() - menu.width() >= area.left())
      menu.moveRight(anchor.left() - 1);
    else if (menu.left() < area.left() && anchor.right() + menu.width() <= area.right())
      menu.moveLeft(anchor.right() + 1);
    return beside(area, menu, anchor);
  }
  return bounded(area, menu);
}

void visibilityChanged(QMenu* menu, const QSystemTrayIcon* tray, bool shown) {
  if (!shown) {
    // A display change can move the window before the hide event arrives.
    for (auto* screen : QGuiApplication::screens()) {
      QObject::disconnect(screen, &QScreen::availableGeometryChanged, menu, &QWidget::close);
      QObject::disconnect(screen, &QScreen::logicalDotsPerInchChanged, menu, &QWidget::close);
    }
    return;
  }

  // At Show the actions are laid out but the native window can still belong
  // to the previous screen. Use the popup's global position first.
  auto* screen = QGuiApplication::screenAt(menu->geometry().center());
  if (!screen && menu->windowHandle()) screen = menu->windowHandle()->screen();
  QRect icon;
  if (tray && menu == tray->contextMenu()) {
    // Keyboard activation can leave the mouse on a different monitor.
    icon = tray->geometry();
    screen = icon.isEmpty() ? nullptr : QGuiApplication::screenAt(icon.center());
    if (!screen) {
      icon = QRect(QCursor::pos(), QSize(1, 1));
      screen = QGuiApplication::screenAt(icon.center());
    }
  }
  if (!screen) return;
  QObject::connect(screen, &QScreen::availableGeometryChanged, menu, &QWidget::close,
                   Qt::UniqueConnection);
  QObject::connect(screen, &QScreen::logicalDotsPerInchChanged, menu, &QWidget::close,
                   Qt::UniqueConnection);
  auto area = workArea(screen);
  if (auto* window = menu->windowHandle()) area = area.marginsRemoved(window->frameMargins());
  if (!icon.isEmpty()) {
    menu->move(forTray(area, icon, menu->size()));
    return;
  }

  const auto rect = menu->geometry();
  QRect anchor;
  QRect parent;
  if (auto* button = qobject_cast<QAbstractButton*>(menu->parentWidget()))
    anchor = QRect(button->mapToGlobal(QPoint()), button->size());
  auto* active = qobject_cast<QMenu*>(QApplication::activePopupWidget());
  if (active && active->activeAction() && active->activeAction()->menu() == menu)
    parent = active->geometry();
  else if (anchor.isEmpty()) {
    const auto cursor = QCursor::pos();
    if (rect.adjusted(-1, -1, 1, 1).contains(cursor) &&
        (qAbs(cursor.x() - rect.left()) <= 1 || !area.contains(rect)))
      anchor = QRect(cursor, QSize(1, 1));
  }
  const auto pos = forPopup(area, rect, anchor, parent);
  if (pos != rect.topLeft()) menu->move(pos);
}
}  // namespace MenuPosition
