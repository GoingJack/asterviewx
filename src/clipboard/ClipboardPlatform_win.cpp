#include "ClipboardPlatform.h"

#include <QGuiApplication>
#include <windows.h>

namespace ClipboardPlatform {
bool concealed() {
  if (QGuiApplication::platformName() != "windows") return false;
  static const UINT exclude =
      RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
  static const UINT ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
  static const UINT include = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
  if (IsClipboardFormatAvailable(exclude) || IsClipboardFormatAvailable(ignore)) return true;
  if (!IsClipboardFormatAvailable(include)) return false;
  if (!OpenClipboard(nullptr)) return true;
  const auto handle = GetClipboardData(include);
  const auto* flag = handle && GlobalSize(handle) >= sizeof(DWORD)
                         ? static_cast<const DWORD*>(GlobalLock(handle))
                         : nullptr;
  const bool skip = !flag || !*flag;
  if (flag) GlobalUnlock(handle);
  CloseClipboard();
  return skip;
}

namespace {
class Window final : public PasteTarget {
 public:
  Window(HWND window, HWND focus, DWORD process, DWORD thread)
      : window_(window), focus_(focus), process_(process), thread_(thread) {}

  bool activate() override {
    if (!valid()) return false;
    return GetForegroundWindow() == window_ || SetForegroundWindow(window_);
  }

  bool paste() override {
    GUITHREADINFO info{sizeof(GUITHREADINFO)};
    if (!valid() || GetForegroundWindow() != window_ || !GetGUIThreadInfo(thread_, &info) ||
        info.hwndFocus != focus_)
      return false;
    for (const auto key : {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN, VK_RWIN})
      if (GetAsyncKeyState(key) & 0x8000) return false;
    INPUT input[4]{};
    for (int i = 0; i < 4; ++i) {
      input[i].type = INPUT_KEYBOARD;
      input[i].ki.wVk = i == 0 || i == 3 ? VK_CONTROL : 'V';
      input[i].ki.dwFlags = i >= 2 ? KEYEVENTF_KEYUP : 0;
    }
    return SendInput(4, input, sizeof(INPUT)) == 4;
  }

 private:
  bool valid() const {
    DWORD process = 0;
    return GetWindowThreadProcessId(window_, &process) == thread_ && process == process_ &&
           IsWindowVisible(window_) && !IsIconic(window_) && IsWindow(focus_);
  }
  HWND window_, focus_;
  DWORD process_, thread_;
};
}  // namespace

std::unique_ptr<PasteTarget> previousWindow() {
  if (QGuiApplication::platformName() != "windows") return {};
  const auto window = GetForegroundWindow();
  DWORD process = 0;
  const auto thread = GetWindowThreadProcessId(window, &process);
  GUITHREADINFO info{sizeof(GUITHREADINFO)};
  if (!window || !thread || process == GetCurrentProcessId() || !GetGUIThreadInfo(thread, &info) ||
      !info.hwndFocus || info.hwndActive != window || info.hwndMenuOwner)
    return {};
  return std::make_unique<Window>(window, info.hwndFocus, process, thread);
}
}  // namespace ClipboardPlatform
