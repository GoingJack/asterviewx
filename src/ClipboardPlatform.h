#pragma once

#include <QtGlobal>
#ifdef Q_OS_MACOS
#include <QtGui/qwindowdefs.h>
#endif
#include <functional>
#include <memory>

namespace ClipboardPlatform {
// Check platform privacy markers before requesting any delayed clipboard data.
bool concealed();
#ifdef Q_OS_MACOS
qint64 changeCount();
// A Cocoa panel can take keyboard focus without activating the whole app.
bool prepareQuickPopup(WId windowId);
// Return to the originating app after a copy without reading its focused
// control, requesting Accessibility access or sending keystrokes.
std::function<void()> popupFocusRestorer();
#endif

class PasteTarget {
 public:
  virtual ~PasteTarget() = default;
  virtual bool activate() = 0;
  virtual bool paste() = 0;
};

// Only called on explicit hotkey invocation with direct paste enabled.
std::unique_ptr<PasteTarget> previousWindow();
}  // namespace ClipboardPlatform
