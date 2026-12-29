#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

#include "ScrollWheel.h"

bool macAutoScrollAllowed() {
  return AXIsProcessTrusted();
}

bool scrollUnderPointer(int direction, quintptr& target, int units) {
  if (!macAutoScrollAllowed()) return false;
  const NSPoint point = NSEvent.mouseLocation;
  const auto window = [NSWindow windowNumberAtPoint:point belowWindowWithWindowNumber:0];
  if (window <= 0 || (target && target != quintptr(window))) return false;
  target = quintptr(window);
  const auto wheel = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel, 1,
                                                   -direction * units * 2 / 3);
  if (!wheel) return false;
  CGEventSetLocation(wheel, CGPointMake(point.x, NSMaxY(NSScreen.screens.firstObject.frame) - point.y));
  CGEventPost(kCGHIDEventTap, wheel);
  CFRelease(wheel);
  return true;
}
