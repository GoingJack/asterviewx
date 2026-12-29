#import <AppKit/AppKit.h>

#include <QtGui/qwindowdefs.h>
#include <QGuiApplication>
#include <QPoint>
#include <QScreen>

// QT_SCREEN_SCALE_FACTORS can add a fractional Qt scale on top of a
// display's native backing scale. AppKit expects the original screen points.
qreal macTestScale(QScreen* screen) {
  const auto screens = NSScreen.screens;
  const auto top = NSMaxY(screens.firstObject.frame);
  const auto origin = screen->geometry().topLeft();
  for (NSScreen* native in screens) {
    if (NSPointInRect(NSMakePoint(origin.x() + 1, top - origin.y() - 1), native.frame))
      return screen->devicePixelRatio() / native.backingScaleFactor;
  }
  return 1;
}

static NSPoint macMousePoint(QPoint point) {
  const auto top = NSMaxY(NSScreen.screens.firstObject.frame);
  if (auto* screen = QGuiApplication::screenAt(point)) {
    const auto origin = screen->geometry().topLeft();
    const auto p = QPointF(origin) + QPointF(point - origin) * macTestScale(screen);
    return NSMakePoint(p.x(), top - p.y());
  }
  return NSMakePoint(point.x(), top - point.y());
}

// Exercise Cocoa's conversion to Qt global positions, including a drag whose
// end lies outside the original window. Keep the events inside this process.
void dragOnMac(WId windowId, QPoint start, QPoint end) {
  NSWindow* window = reinterpret_cast<NSView*>(windowId).window;
  const auto send = [&](NSEventType type, NSPoint screen) {
    NSEvent* event = [NSEvent mouseEventWithType:type
                                      location:[window convertPointFromScreen:screen]
                                 modifierFlags:0
                                     timestamp:NSProcessInfo.processInfo.systemUptime
                                  windowNumber:window.windowNumber
                                       context:nil eventNumber:0 clickCount:1 pressure:1];
    [window sendEvent:event];
  };
  const auto from = macMousePoint(start), to = macMousePoint(end);
  send(NSEventTypeLeftMouseDown, from);
  if (start != end) {
    // Continue sending moves to the original panel after crossing the seam.
    for (int step = 1; step <= 12; ++step) {
      const auto fraction = step / 12.0;
      send(NSEventTypeLeftMouseDragged, NSMakePoint(from.x + (to.x - from.x) * fraction,
                                                   from.y + (to.y - from.y) * fraction));
    }
  }
  send(NSEventTypeLeftMouseUp, to);
}

void disableTestWindowAnimation(WId id) {
  reinterpret_cast<NSView*>(id).window.animationBehavior = NSWindowAnimationBehaviorNone;
}

bool screenshotHasKeyboardFocus(WId id) {
  return reinterpret_cast<NSView*>(id).window.isKeyWindow;
}

bool screenshotPanelMatchesDisplay(WId id, int topInset) {
  NSWindow* window = reinterpret_cast<NSView*>(id).window;
  if (window.styleMask & NSWindowStyleMaskResizable) return false;
  if (@available(macOS 12.0, *)) return qRound(window.screen.safeAreaInsets.top) == topInset;
  return topInset == 0;
}

qint64 frontmostProcessId() {
  return NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
}

// Qt's topLevelAt skips other processes, including the Dock. Ask AppKit
// which window would receive the click without moving the user's pointer.
bool screenshotCoversDock(WId id) {
  NSWindow* window = reinterpret_cast<NSView*>(id).window;
  if (!window.screen || window.level <= CGWindowLevelForKey(kCGDockWindowLevelKey)) return false;
  const auto frame = window.screen.frame;
  if (!NSEqualRects(frame, window.frame)) return false;
  const NSPoint probes[] = {
      NSMakePoint(NSMidX(frame), NSMinY(frame) + 12),
      NSMakePoint(NSMinX(frame) + 12, NSMidY(frame)),
      NSMakePoint(NSMaxX(frame) - 12, NSMidY(frame)),
  };
  for (auto point : probes) {
    if ([NSWindow windowNumberAtPoint:point belowWindowWithWindowNumber:0] != window.windowNumber)
      return false;
  }
  return true;
}
