#include "ScreenshotPicker.h"

#import <ApplicationServices/ApplicationServices.h>

void ScreenshotPicker::captureWindows(QScreen*) {
  // Start with the whole window, even when Accessibility is available.
  // Tab opts into the existing control picker for this screenshot.
  windowOnly_ = true;
  const auto list = CGWindowListCopyWindowInfo(
      kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
  if (!list) return;
  const bool accessible = AXIsProcessTrusted();
  const auto normal = CGWindowLevelForKey(kCGNormalWindowLevelKey);
  const auto dock = CGWindowLevelForKey(kCGDockWindowLevelKey);
  for (CFIndex i = 0; i < CFArrayGetCount(list); ++i) {
    const auto entry = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
    // Preserve the front-to-back order of windows and panels. A transparent
    // HUD can report alpha 1 and cover the entire display at the Dock level.
    const auto layer = static_cast<CFNumberRef>(CFDictionaryGetValue(entry, kCGWindowLayer));
    const auto alpha = static_cast<CFNumberRef>(CFDictionaryGetValue(entry, kCGWindowAlpha));
    int level = 0;
    double opacity = 1;
    if (!layer || !CFNumberGetValue(layer, kCFNumberIntType, &level) ||
        level < normal || level >= dock) continue;
    if (alpha && CFNumberGetValue(alpha, kCFNumberDoubleType, &opacity) && opacity <= 0) continue;
    const auto box = static_cast<CFDictionaryRef>(CFDictionaryGetValue(entry, kCGWindowBounds));
    const auto owner = static_cast<CFNumberRef>(CFDictionaryGetValue(entry, kCGWindowOwnerPID));
    CGRect r{};
    if (!box || !CGRectMakeWithDictionaryRepresentation(box, &r)) continue;
    const QRect frame(qRound(r.origin.x), qRound(r.origin.y),
                      qRound(r.size.width), qRound(r.size.height));
    if (!desktop_.intersects(frame) || frame.width() < 5 || frame.height() < 5) continue;
    if (level > normal && frame.contains(desktop_)) continue;
    int pid = 0;
    if (accessible && owner) CFNumberGetValue(owner, kCFNumberIntType, &pid);
    windows_.append(Window{quintptr(pid), frame, {}});
  }
  CFRelease(list);
}

QVector<QRect> ScreenshotPicker::accessibleControls(quintptr handle, QPoint point) {
  QVector<QRect> result;
  auto app = AXUIElementCreateApplication(static_cast<pid_t>(handle));
  if (!app) return result;
  AXUIElementSetMessagingTimeout(app, 0.2f);
  AXUIElementRef hit = nullptr;
  AXUIElementCopyElementAtPosition(app, point.x(), point.y(), &hit);
  CFRelease(app);
  if (!hit) return result;
  CFTypeRef pos = nullptr, size = nullptr;
  AXUIElementCopyAttributeValue(hit, kAXPositionAttribute, &pos);
  AXUIElementCopyAttributeValue(hit, kAXSizeAttribute, &size);
  CGPoint p{};
  CGSize s{};
  if (pos && size && CFGetTypeID(pos) == AXValueGetTypeID() && CFGetTypeID(size) == AXValueGetTypeID() &&
      AXValueGetValue(static_cast<AXValueRef>(pos), kAXValueTypeCGPoint, &p) &&
      AXValueGetValue(static_cast<AXValueRef>(size), kAXValueTypeCGSize, &s))
    result.append(QRect(qRound(p.x), qRound(p.y), qRound(s.width), qRound(s.height)));
  if (pos) CFRelease(pos);
  if (size) CFRelease(size);
  CFRelease(hit);
  return result;
}
