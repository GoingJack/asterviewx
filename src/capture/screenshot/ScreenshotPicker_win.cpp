#include "ScreenshotPicker.h"
#include "platform/WindowsMonitor.h"

#include <QElapsedTimer>
#include <QWidget>
#include <dwmapi.h>
#include <UIAutomation.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;

QRect bounds(const RECT& r) {
  return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

BOOL CALLBACK collectChild(HWND hwnd, LPARAM data) {
  auto& window = *reinterpret_cast<ScreenshotPicker::Window*>(data);
  RECT r{};
  if (IsWindowVisible(hwnd) && GetWindowRect(hwnd, &r)) {
    const QRect child = bounds(r).intersected(window.bounds);
    if (!child.isEmpty() && child != window.bounds) window.controls.append(child);
  }
  return window.controls.size() < 1024;
}

struct Snapshot {
  QRect screen;
  QVector<ScreenshotPicker::Window>* windows;
};

BOOL CALLBACK collectWindow(HWND hwnd, LPARAM data) {
  auto& snapshot = *reinterpret_cast<Snapshot*>(data);
  if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || hwnd == GetShellWindow()) return TRUE;
  const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
  if (style & WS_EX_TRANSPARENT) return TRUE;
  DWORD cloaked = 0;
  if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
    return TRUE;
  RECT r{};
  if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) &&
      !GetWindowRect(hwnd, &r)) return TRUE;
  const auto frame = bounds(r);
  if (!frame.intersects(snapshot.screen) || frame.width() < 5 || frame.height() < 5)
    return TRUE;
  auto id = reinterpret_cast<quintptr>(hwnd);
  ScreenshotPicker::Window window{id, frame, {}};
  EnumChildWindows(hwnd, collectChild, reinterpret_cast<LPARAM>(&window));
  // Qt controls need not have individual native handles. Resolve our own
  // widgets locally, never via a cross-thread call back into this process.
  if (auto* widget = QWidget::find(reinterpret_cast<WId>(hwnd))) {
    const auto ratio = widget->devicePixelRatioF();
    POINT origin{};
    ClientToScreen(hwnd, &origin);
    for (auto* child : widget->findChildren<QWidget*>()) {
      if (child->window() != widget || !child->isVisible()) continue;
      const QRect visible = child->visibleRegion().boundingRect();
      if (visible.isEmpty()) continue;
      window.controls.append(QRect(QPoint(origin.x, origin.y) +
                                       child->mapTo(widget, visible.topLeft()) * ratio,
                                   visible.size() * ratio));
    }
    window.handle = 0;
  }
  snapshot.windows->append(std::move(window));
  return TRUE;
}

QVector<QRect> controlsAt(HWND hwnd, QPoint point) {
  QVector<QRect> found;
  ComPtr<IUIAutomation2> automation;
  if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&automation)))) return found;
  automation->put_ConnectionTimeout(200);
  automation->put_TransactionTimeout(250);
  ComPtr<IUIAutomationElement> parent;
  ComPtr<IUIAutomationCacheRequest> cache;
  ComPtr<IUIAutomationCondition> all;
  if (FAILED(automation->ElementFromHandle(hwnd, &parent)) || !parent ||
      FAILED(automation->CreateCacheRequest(&cache)) ||
      FAILED(cache->AddProperty(UIA_BoundingRectanglePropertyId)) ||
      FAILED(cache->AddProperty(UIA_ControlTypePropertyId)) ||
      FAILED(automation->CreateTrueCondition(&all))) return found;

  // Start from the window captured before the mask was visible. Desktop
  // ElementFromPoint would return the mask itself. Only fetch geometry/type
  // for children along the pointer's path, never names, values or text.
  QElapsedTimer clock;
  clock.start();
  for (int depth = 0; depth < 24 && clock.elapsed() < 350; ++depth) {
    ComPtr<IUIAutomationElementArray> children;
    if (FAILED(parent->FindAllBuildCache(TreeScope_Children, all.Get(), cache.Get(), &children)) ||
        !children) break;
    int count = 0;
    if (FAILED(children->get_Length(&count))) break;
    ComPtr<IUIAutomationElement> next;
    qint64 smallest = LLONG_MAX;
    for (int i = 0; i < count && i < 1024; ++i) {
      ComPtr<IUIAutomationElement> child;
      RECT r{};
      CONTROLTYPEID type = 0;
      if (FAILED(children->GetElement(i, &child)) || !child ||
          FAILED(child->get_CachedBoundingRectangle(&r))) continue;
      const auto area = bounds(r);
      if (!area.contains(point)) continue;
      child->get_CachedControlType(&type);
      if (!found.contains(area)) found.append(area);
      // A label or glyph inside a button belongs to the same click target.
      if (type == UIA_ButtonControlTypeId || type == UIA_CheckBoxControlTypeId ||
          type == UIA_RadioButtonControlTypeId || type == UIA_MenuItemControlTypeId ||
          type == UIA_TabItemControlTypeId || type == UIA_EditControlTypeId) return found;
      const qint64 size = qint64(area.width()) * area.height();
      if (size < smallest) {
        next = child;
        smallest = size;
      }
    }
    if (!next) break;
    parent = std::move(next);
  }
  return found;
}
}  // namespace

void ScreenshotPicker::captureWindows(QScreen* screen) {
  MONITORINFO info{};
  info.cbSize = sizeof(info);
  if (!GetMonitorInfoW(monitorForScreen(screen), &info)) return;
  desktop_ = bounds(info.rcMonitor);
  Snapshot snapshot{desktop_, &windows_};
  EnumWindows(collectWindow, reinterpret_cast<LPARAM>(&snapshot));
}

QVector<QRect> ScreenshotPicker::accessibleControls(quintptr handle, QPoint point) {
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return {};
  const auto result = controlsAt(reinterpret_cast<HWND>(handle), point);
  CoUninitialize();
  return result;
}
