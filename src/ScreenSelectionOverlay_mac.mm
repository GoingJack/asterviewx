#import <AppKit/AppKit.h>

#include <QtGui/qwindowdefs.h>

// Qt's macOS WId is the NSView pointer. Its NSWindow owns the sharing policy.
// This is still useful for screen-sharing clients, but AVCaptureScreenInput
// may include the window on recent macOS versions; the overlay therefore
// hides before recording begins in the legacy capture path.
void setScreenRecordingOverlayExcluded(WId windowId, bool excluded) {
  NSView* view = reinterpret_cast<NSView*>(windowId);
  NSWindow* window = view ? view.window : nil;
  if (window) window.sharingType = excluded ? NSWindowSharingNone : NSWindowSharingReadOnly;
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
