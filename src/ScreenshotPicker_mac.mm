#include "ScreenshotPicker.h"

#import <ApplicationServices/ApplicationServices.h>

void ScreenshotPicker::captureWindows(QScreen*) {
  const auto list = CGWindowListCopyWindowInfo(
      kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
  if (!list) return;
  const bool accessible = AXIsProcessTrusted();
  for (CFIndex i = 0; i < CFArrayGetCount(list); ++i) {
    const auto entry = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
    const auto box = static_cast<CFDictionaryRef>(CFDictionaryGetValue(entry, kCGWindowBounds));
    const auto owner = static_cast<CFNumberRef>(CFDictionaryGetValue(entry, kCGWindowOwnerPID));
    CGRect r{};
    if (!box || !CGRectMakeWithDictionaryRepresentation(box, &r)) continue;
    const QRect frame(qRound(r.origin.x), qRound(r.origin.y),
                      qRound(r.size.width), qRound(r.size.height));
    if (!desktop_.intersects(frame) || frame.width() < 5 || frame.height() < 5) continue;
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
      AXValueGetValue(static_cast<AXValueRef>(pos), kAXValueCGPointType, &p) &&
      AXValueGetValue(static_cast<AXValueRef>(size), kAXValueCGSizeType, &s))
    result.append(QRect(qRound(p.x), qRound(p.y), qRound(s.width), qRound(s.height)));
  if (pos) CFRelease(pos);
  if (size) CFRelease(size);
  CFRelease(hit);
  return result;
}
