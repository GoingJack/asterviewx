#include "GlobalShortcut.h"

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QSocketNotifier>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <Carbon/Carbon.h>
#elif defined(ASTER_X11)
#include <xcb/xcb.h>
#include <xcb/xcb_keysyms.h>
#include <cstdlib>
#endif

namespace {

#ifdef Q_OS_MACOS
constexpr UInt32 macDigits[] = {29, 18, 19, 20, 21, 23, 22, 26, 28, 25};
#endif

int combination(const QKeySequence& sequence) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  return sequence[0].toCombined();
#else
  return sequence[0];
#endif
}

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
int nextHotkeyId() {
  static int id = 0x5100;
  if (id == 0xbfff) id = 0x5100;
  return ++id;
}
#endif
}  // namespace

class GlobalShortcut::Registration final : public QAbstractNativeEventFilter {
 public:
  explicit Registration(GlobalShortcut* owner) : owner_(owner) {}
  bool install(const QKeySequence& shortcut, bool* occupied) {
    const int combo = combination(shortcut);
    const int key = combo & ~int(Qt::KeyboardModifierMask);
    const bool ctrl = combo & Qt::CTRL;
    const bool alt = combo & Qt::ALT;
    const bool shift = combo & Qt::SHIFT;
    const bool meta = combo & Qt::META;
#ifdef Q_OS_WIN
    const UINT modifiers = MOD_NOREPEAT | (ctrl ? MOD_CONTROL : 0) | (shift ? MOD_SHIFT : 0) |
                           (alt ? MOD_ALT : 0) | (meta ? MOD_WIN : 0);
    const UINT vk = key >= Qt::Key_F1 ? VK_F1 + key - Qt::Key_F1 : key;
    id_ = nextHotkeyId();
    if (!RegisterHotKey(nullptr, id_, modifiers, vk)) {
      if (occupied) *occupied = GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED;
      return false;
    }
    QCoreApplication::instance()->installNativeEventFilter(this);
    installed_ = true;
    return true;
#elif defined(Q_OS_MACOS)
    const UInt32 modifiers = (ctrl ? cmdKey : 0) | (meta ? controlKey : 0) | (alt ? optionKey : 0) |
                             (shift ? shiftKey : 0);
    // Physical ANSI codes for the public set of supported key equivalents.
    static const UInt32 letters[] = {0,  11, 8,  2,  14, 3, 5,  4,  34, 38, 40, 37, 46,
                                     45, 31, 35, 12, 15, 1, 17, 32, 9,  13, 7,  16, 6};
    static const UInt32 function[] = {122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111};
    const UInt32 code = key >= Qt::Key_F1  ? function[key - Qt::Key_F1]
                        : key >= Qt::Key_A ? letters[key - Qt::Key_A]
                                           : macDigits[key - Qt::Key_0];
    EventTypeSpec spec{kEventClassKeyboard, kEventHotKeyPressed};
    if (InstallApplicationEventHandler(&Registration::hotKey, 1, &spec, this, &handler_) != noErr)
      return false;
    id_ = static_cast<UInt32>(nextHotkeyId());
    const auto result = RegisterEventHotKey(code, modifiers, {0x41565831, id_},
                                             GetApplicationEventTarget(), 0, &hotkey_);
    if (occupied) *occupied = result == eventHotKeyExistsErr;
    return result == noErr;
#elif defined(ASTER_X11)
    if (QGuiApplication::platformName() != "xcb" ||
        qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland")
      return false;
    int screen = 0;
    display_ = xcb_connect(nullptr, &screen);
    if (!display_ || xcb_connection_has_error(display_)) return false;
    auto roots = xcb_setup_roots_iterator(xcb_get_setup(display_));
    for (; screen > 0 && roots.rem; --screen) xcb_screen_next(&roots);
    if (!roots.rem) return false;
    const unsigned modifiers = (ctrl ? XCB_MOD_MASK_CONTROL : 0) | (alt ? XCB_MOD_MASK_1 : 0) |
                               (shift ? XCB_MOD_MASK_SHIFT : 0) | (meta ? XCB_MOD_MASK_4 : 0);
    // X keysyms for digits and Latin letters use ASCII. F1 starts at 0xffbe.
    const xcb_keysym_t sym = key >= Qt::Key_F1  ? 0xffbe + key - Qt::Key_F1
                             : key >= Qt::Key_A ? key - Qt::Key_A + 'a'
                                                : key;
    auto* symbols = xcb_key_symbols_alloc(display_);
    if (!symbols) return false;
    auto* codes = xcb_key_symbols_get_keycode(symbols, sym);
    keycode_ = codes ? codes[0] : 0;
    std::free(codes);
    xcb_key_symbols_free(symbols);
    if (!keycode_) return false;
    // Grab CapsLock/NumLock variants on a dedicated connection. A failed
    // checked request leaves the application's existing shortcut in place.
    for (unsigned mask : {0U, unsigned(XCB_MOD_MASK_LOCK), unsigned(XCB_MOD_MASK_2),
                          unsigned(XCB_MOD_MASK_LOCK | XCB_MOD_MASK_2)}) {
      auto cookie = xcb_grab_key_checked(display_, false, roots.data->root, modifiers | mask,
                                         keycode_, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC);
      if (auto* error = xcb_request_check(display_, cookie)) {
        if (occupied) *occupied = error->error_code == XCB_ACCESS;
        std::free(error);
        return false;
      }
    }
    notifier_ =
        std::make_unique<QSocketNotifier>(xcb_get_file_descriptor(display_), QSocketNotifier::Read);
    QObject::connect(notifier_.get(), &QSocketNotifier::activated, owner_, [this] {
      while (auto* event = xcb_poll_for_event(display_)) {
        if ((event->response_type & 127) == XCB_KEY_PRESS &&
            reinterpret_cast<xcb_key_press_event_t*>(event)->detail == keycode_)
          dispatch();
        std::free(event);
      }
      if (xcb_connection_has_error(display_)) notifier_->setEnabled(false);
    });
    return true;
#else
    return false;
#endif
  }

  ~Registration() override {
#ifdef Q_OS_WIN
    if (installed_) {
      QCoreApplication::instance()->removeNativeEventFilter(this);
      UnregisterHotKey(nullptr, id_);
    }
#elif defined(Q_OS_MACOS)
    if (hotkey_) UnregisterEventHotKey(hotkey_);
    if (handler_) RemoveEventHandler(handler_);
#elif defined(ASTER_X11)
    notifier_.reset();
    if (display_) xcb_disconnect(display_);
#endif
  }

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
#else
  bool nativeEventFilter(const QByteArray&, void* message, long*) override {
#endif
#ifdef Q_OS_WIN
    auto* msg = static_cast<MSG*>(message);
    if (msg->message == WM_HOTKEY && msg->wParam == static_cast<WPARAM>(id_)) {
      dispatch();
      return true;
    }
#else
    Q_UNUSED(message);
#endif
    return false;
  }

 private:
  void dispatch() { QTimer::singleShot(0, owner_, &GlobalShortcut::triggered); }
  GlobalShortcut* owner_;
#ifdef Q_OS_WIN
  int id_ = 0;
  bool installed_ = false;
#elif defined(Q_OS_MACOS)
  static OSStatus hotKey(EventHandlerCallRef, EventRef event, void* context) {
    auto* registration = static_cast<Registration*>(context);
    EventHotKeyID hotkey{};
    if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, nullptr,
                          sizeof(hotkey), nullptr, &hotkey) != noErr ||
        hotkey.signature != 0x41565831 || hotkey.id != registration->id_)
      return eventNotHandledErr;
    registration->dispatch();
    return noErr;
  }
  EventHotKeyRef hotkey_ = nullptr;
  EventHandlerRef handler_ = nullptr;
  UInt32 id_ = 0;
#elif defined(ASTER_X11)
xcb_connection_t* display_ = nullptr;
std::unique_ptr<QSocketNotifier> notifier_;
xcb_keycode_t keycode_ = 0;
#endif
};

GlobalShortcut::GlobalShortcut(QObject* parent) : QObject(parent) {
}
GlobalShortcut::~GlobalShortcut() = default;

int GlobalShortcut::baseKey(const QKeyEvent& event) {
  // Qt can deliver the typed symbol (e.g. '$' for Shift+4). Register the
  // same number-row key the OS reports, irrespective of the keyboard layout.
  const int key = event.key();
  if (event.modifiers() & Qt::KeypadModifier) return key;
#ifdef Q_OS_WIN
  const auto vk = event.nativeVirtualKey();
  if (vk >= '0' && vk <= '9') return int(vk);
  if (vk) return key;
#elif defined(Q_OS_MACOS)
  const auto vk = event.nativeVirtualKey();
  for (int i = 0; i < 10; ++i)
    if (vk == macDigits[i]) return Qt::Key_0 + i;
  if (vk) return key;
#endif
  // Events without a native key and X11 keysyms can contain only the symbol.
  if (event.modifiers() & Qt::ShiftModifier) {
    constexpr char shifted[] = ")!@#$%^&*(";
    for (int i = 0; i < 10; ++i)
      if (key == shifted[i]) return Qt::Key_0 + i;
  }
  return key;
}

bool GlobalShortcut::supported(const QKeySequence& shortcut) {
  if (shortcut.count() != 1) return false;
  const int combo = combination(shortcut);
  const int key = combo & ~int(Qt::KeyboardModifierMask);
  if (combo & (Qt::KeypadModifier | Qt::GroupSwitchModifier)) return false;
  if (key >= Qt::Key_F1 && key <= Qt::Key_F12) return true;
  return (combo & (Qt::CTRL | Qt::ALT | Qt::META)) &&
         ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9));
}

bool GlobalShortcut::setSequence(const QKeySequence& sequence, bool* occupied) {
  if (occupied) *occupied = false;
  if (sequence == sequence_) return true;
  std::unique_ptr<Registration> next;
  if (!sequence.isEmpty()) {
    if (!supported(sequence)) return false;
    next = std::make_unique<Registration>(this);
    if (!next->install(sequence, occupied)) return false;
  }
  registration_ = std::move(next);
  sequence_ = sequence;
  return true;
}
