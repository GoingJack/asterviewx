#include "ClipboardPlatform.h"

#include <QGuiApplication>
#include <QLibrary>
#include <QWindow>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>

namespace ClipboardPlatform {
bool concealed() {
  return false;
}  // X11 hints travel in QMimeData.

namespace {
class XTarget final : public PasteTarget {
 public:
  XTarget() : display_(XOpenDisplay(nullptr)), xtst_("Xtst", 6) {}
  ~XTarget() override {
    if (display_) XCloseDisplay(display_);
  }

  bool capture() {
    if (!display_) return false;
    active_ = XInternAtom(display_, "_NET_ACTIVE_WINDOW", True);
    if (!active_) return false;
    window_ = activeWindow();
    focus_ = focusWindow();
    if (!window_ || focus_ == None || focus_ == PointerRoot) return false;
    for (auto* window : QGuiApplication::topLevelWindows())
      if (window->isVisible() && window->winId() == window_) return false;
    fakeKey_ = reinterpret_cast<FakeKey>(xtst_.resolve("XTestFakeKeyEvent"));
    return fakeKey_ != nullptr;
  }

  bool activate() override {
    if (activeWindow() == window_) return true;
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.message_type = active_;
    event.xclient.window = window_;
    event.xclient.format = 32;
    event.xclient.data.l[0] = 2;
    const auto sent = XSendEvent(display_, DefaultRootWindow(display_), False,
                                 SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(display_);
    return sent;
  }

  bool paste() override {
    const auto control = XKeysymToKeycode(display_, XK_Control_L);
    const auto v = XKeysymToKeycode(display_, XK_v);
    if (!control || !v || activeWindow() != window_ || focusWindow() != focus_) return false;
    bool ok = fakeKey_(display_, control, True, 0);
    ok &= bool(fakeKey_(display_, v, True, 0));
    ok &= bool(fakeKey_(display_, v, False, 0));
    ok &= bool(fakeKey_(display_, control, False, 0));
    XFlush(display_);
    return ok;
  }

 private:
  Window activeWindow() const {
    unsigned char* data = nullptr;
    Atom type = None;
    int format = 0;
    unsigned long count = 0, after = 0;
    XGetWindowProperty(display_, DefaultRootWindow(display_), active_, 0, 1, False, XA_WINDOW,
                       &type, &format, &count, &after, &data);
    const auto result = data && count == 1 && type == XA_WINDOW && format == 32
                            ? *reinterpret_cast<Window*>(data)
                            : None;
    if (data) XFree(data);
    return result;
  }

  Window focusWindow() const {
    Window focus = None;
    int revert = 0;
    XGetInputFocus(display_, &focus, &revert);
    return focus;
  }

  using FakeKey = int (*)(Display*, unsigned int, Bool, unsigned long);
  Display* display_;
  QLibrary xtst_;
  FakeKey fakeKey_ = nullptr;
  Atom active_ = None;
  Window window_ = None, focus_ = None;
};
}  // namespace

std::unique_ptr<PasteTarget> previousWindow() {
  if (QGuiApplication::platformName() != "xcb" ||
      qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland")
    return {};
  auto target = std::make_unique<XTarget>();
  if (!target->capture()) return {};
  return target;
}
}  // namespace ClipboardPlatform
