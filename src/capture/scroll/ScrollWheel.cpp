#include "ScrollWheel.h"

ScrollPacer::Action ScrollPacer::advance(qint64 now, qint64 travel, int direction, int height,
                                         bool pending) {
  if (pending) {
    if (pendingSince_ < 0) pendingSince_ = now;
    if (now - pendingSince_ >= 850) return Action::Unstable;
  } else {
    pendingSince_ = -1;
  }
  if (sent_ < 0) {
    if (pending) return Action::Wait;
    direction_ = direction;
    observed_ = travel;
#if !defined(ASTER_X11)
    units_ = height < 180 ? 30 : height < 320 ? 60 : 120;
#endif
  } else {
    if (direction != direction_) return Action::Reversed;
    if (travel != observed_) {
      distance_ += travel - observed_;
      observed_ = travel;
      lastChange_ = now;
      return Action::Wait;
    }
    if (pending) return Action::Wait;
    if (distance_) {
      // Wait out smooth motion. Small steps can run faster, large ones
      // need a longer quiet period and a smaller subsequent wheel delta.
      const int percent = int(100 * distance_ / qMax(1, height));
      const int quiet = percent > 40 ? 145 : percent > 20 ? 95 : 70;
      if (now - lastChange_ < quiet) return Action::Wait;
      if (percent >= 65 || (percent > 50 && units_ == 30)) return Action::TooLarge;
#if !defined(ASTER_X11)
      // Doubling a 19% step would immediately cross the 35% threshold.
      // Leave a margin for sub-pixel rounding and variable header height.
      if (percent > 35)
        units_ = qMax(30, units_ / 2);
      else if (percent < 17)
        units_ = qMin(120, units_ * 2);
#endif
      // A stalled page can replay every queued wheel event in one frame.
      // Use measured movement to keep all outstanding input within half
      // the moving area, and never issue more than one delayed retry.
      const auto safe = int(qint64(height) * sentUnits_ / (2 * distance_));
      silentLimit_ = qBound(units_, safe, units_ * 2);
      sentUnits_ = 0;
      distance_ = 0;
    } else if (silentLimit_) {
      if (now - stepStarted_ >= 1550) return Action::Stopped;
      if (now - sent_ < 550 || sentUnits_ + units_ > silentLimit_) return Action::Wait;
    } else {
      // Only the initial probe has no calibration. Some controls need
      // fractional ticks to add up to a full notch before they react.
      if (now - sent_ < (sentUnits_ < 120 ? 250 : 525)) return Action::Wait;
      if (height < 180 && sentUnits_ >= 60) return Action::TooLarge;
      if (height < 320 && sentUnits_ >= 120) return Action::Stopped;
      if (sentUnits_ >= 240) return Action::Stopped;
    }
  }
  if (!sentUnits_) stepStarted_ = now;
  sent_ = now;
  sentUnits_ += units_;
  return Action::Send;
}

#ifdef Q_OS_WIN
#include <windows.h>

bool scrollUnderPointer(int direction, quintptr& target, int units) {
  POINT point;
  if (!GetCursorPos(&point)) return false;
  HWND window = WindowFromPoint(point);
  const auto root = reinterpret_cast<quintptr>(GetAncestor(window, GA_ROOT));
  if (!root || (target && target != root)) return false;
  target = root;
  // Address the control under the pointer, even when the user has turned
  // off Windows' "scroll inactive windows" setting.
  return PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, -direction * units),
                      MAKELPARAM(point.x, point.y)) != FALSE;
}
#elif defined(ASTER_X11)
#include <QLibrary>
#include <X11/Xlib.h>

bool scrollUnderPointer(int direction, quintptr& target, int) {
  using FakeButton = int (*)(Display*, unsigned, Bool, unsigned long);
  static QLibrary xtst("Xtst", 6);
  static auto fake = reinterpret_cast<FakeButton>(xtst.resolve("XTestFakeButtonEvent"));
  if (!fake) return false;
  Display* display = XOpenDisplay(nullptr);
  if (!display) return false;
  Window root, child;
  int x, y, localX, localY;
  unsigned mask;
  bool ok = false;
  for (int i = 0; i < ScreenCount(display); ++i) {
    if (!XQueryPointer(display, RootWindow(display, i), &root, &child, &x, &y, &localX, &localY,
                       &mask))
      continue;
    if (!child || (target && target != child)) break;
    target = child;
    const unsigned button = direction > 0 ? 5 : 4;
    ok = fake(display, button, True, 0) && fake(display, button, False, 0);
    break;
  }
  XCloseDisplay(display);
  return ok;
}
#endif
