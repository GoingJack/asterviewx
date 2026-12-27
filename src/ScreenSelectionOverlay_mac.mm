#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

#include "ScrollWheel.h"
#include <QtGui/qwindowdefs.h>

bool scrollUnderPointer(int direction, quintptr& target, int units) {
  if (!AXIsProcessTrusted()) return false;
  const auto window = [NSWindow windowNumberAtPoint:NSEvent.mouseLocation belowWindowWithWindowNumber:0];
  if (window <= 0 || (target && target != quintptr(window))) return false;
  target = quintptr(window);
  const auto wheel = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel, 1,
                                                   -direction * units * 2 / 3);
  if (!wheel) return false;
  CGEventPost(kCGHIDEventTap, wheel);
  CFRelease(wheel);
  return true;
}

// The recording mask is visual only after capture begins. Keep it in a
// separate native window from the toolbar and pass every click through to the
// application underneath, with a dedicated selection mask and toolbar.
void setScreenRecordingOverlayClickThrough(WId windowId, bool enabled) {
  NSView* view = reinterpret_cast<NSView*>(windowId);
  NSWindow* window = view ? view.window : nil;
  if (window) window.ignoresMouseEvents = enabled;
}

// The recording setup is a transient dialog. It exposes only
// the close traffic-light, so hide minimize and zoom after Qt creates the
// native NSWindow (showEvent guarantees that lifecycle point).
void setMacWindowCloseOnly(WId windowId) {
  NSView* view = reinterpret_cast<NSView*>(windowId);
  NSWindow* window = view ? view.window : nil;
  if (!window) return;
  [[window standardWindowButton:NSWindowMiniaturizeButton] setHidden:YES];
  [[window standardWindowButton:NSWindowZoomButton] setHidden:YES];
}
