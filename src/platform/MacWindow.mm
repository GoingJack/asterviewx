#import <AppKit/AppKit.h>

#include "MacWindow.h"

#include <QGuiApplication>

namespace MacWindow {
// Fixed-size dialogs expose only the close traffic light. The common frame
// calls this after Qt creates the native NSWindow.
void setCloseOnly(WId windowId) {
  NSView* view = (__bridge NSView*)reinterpret_cast<void*>(windowId);
  NSWindow* window = view ? view.window : nil;
  if (!window) return;
  [[window standardWindowButton:NSWindowMiniaturizeButton] setHidden:YES];
  [[window standardWindowButton:NSWindowZoomButton] setHidden:YES];
}

bool prepareQuickPopup(WId windowId) {
  if (QGuiApplication::platformName() != "cocoa") return false;
  NSView* view = (__bridge NSView*)reinterpret_cast<void*>(windowId);
  NSWindow* panel = view.window;
  if (![panel isKindOfClass:NSPanel.class]) return false;
  panel.hidesOnDeactivate = NO;
  panel.styleMask |= NSWindowStyleMaskNonactivatingPanel;
  panel.collectionBehavior |= NSWindowCollectionBehaviorMoveToActiveSpace;
  return true;
}

std::function<void()> popupFocusRestorer() {
  if (QGuiApplication::platformName() != "cocoa") return {};
  NSRunningApplication* origin = NSWorkspace.sharedWorkspace.frontmostApplication;
  if (!origin || origin.processIdentifier == NSRunningApplication.currentApplication.processIdentifier)
    return {};
  return [origin] {
    if (NSRunningApplication.currentApplication.active && !origin.terminated)
      [origin activateWithOptions:0];
  };
}
}  // namespace MacWindow
