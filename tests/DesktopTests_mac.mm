#import <AppKit/AppKit.h>

#include <QtGui/qwindowdefs.h>

void disableTestWindowAnimation(WId id) {
  reinterpret_cast<NSView*>(id).window.animationBehavior = NSWindowAnimationBehaviorNone;
}

bool screenshotHasKeyboardFocus(WId id) {
  return reinterpret_cast<NSView*>(id).window.isKeyWindow;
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
