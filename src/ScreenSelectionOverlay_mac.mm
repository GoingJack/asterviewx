#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

#include "ScrollWheel.h"
#include <QGuiApplication>
#include <QtGui/qwindowdefs.h>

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

// Qt maps WindowStaysOnTopHint to the modal panel level, below the Dock.
// The frozen screenshot must receive clicks over the whole screen, while
// recording keeps the normal Qt level so the live desktop stays usable.
void setMacSelectionLevel(WId windowId, bool screenshot) {
  if (QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
  NSView* view = reinterpret_cast<NSView*>(windowId);
  view.window.level = screenshot ? NSStatusWindowLevel + 1 : NSModalPanelWindowLevel;
}

void prepareMacSelectionWindow(WId windowId, bool screenshot) {
  if (QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
  NSWindow* window = reinterpret_cast<NSView*>(windowId).window;
  // Qt tool panels normally disappear while another app is active, even
  // when AppKit reports the panel as visible and key.
  window.hidesOnDeactivate = !screenshot;
  if (screenshot) {
    window.styleMask |= NSWindowStyleMaskNonactivatingPanel;
    window.collectionBehavior |= NSWindowCollectionBehaviorMoveToActiveSpace;
  } else {
    window.styleMask &= ~NSWindowStyleMaskNonactivatingPanel;
    window.collectionBehavior &= ~NSWindowCollectionBehaviorMoveToActiveSpace;
  }
  window.ignoresMouseEvents = NO;
  setMacSelectionLevel(windowId, screenshot);
}

// The recording mask is visual only after capture begins. Keep it in a
// separate native window from the toolbar and pass every click through to the
// application underneath, with a dedicated selection mask and toolbar.
void setScreenRecordingOverlayClickThrough(WId windowId, bool enabled) {
  // The offscreen Qt backend uses integer window IDs, not NSView pointers.
  if (QGuiApplication::platformName() != QStringLiteral("cocoa")) return;
  NSView* view = reinterpret_cast<NSView*>(windowId);
  NSWindow* window = view ? view.window : nil;
  if (window && window.ignoresMouseEvents != enabled) window.ignoresMouseEvents = enabled;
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
