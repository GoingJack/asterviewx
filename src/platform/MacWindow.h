#pragma once

#include <QtGui/qwindowdefs.h>
#include <functional>

namespace MacWindow {
void setCloseOnly(WId windowId);

// A Cocoa panel can take keyboard focus without activating the whole app.
bool prepareQuickPopup(WId windowId);

// Restore focus to the originating app without reading its focused
// control, requesting Accessibility access or sending keystrokes.
std::function<void()> popupFocusRestorer();
}  // namespace MacWindow
