#include "ScreenshotPicker.h"

#include <QScreen>
#include <xcb/xcb.h>
#include <cstdlib>
#include <memory>

namespace {
template <typename T>
auto reply(T* value) {
  return std::unique_ptr<T, decltype(&std::free)>(value, &std::free);
}

QVector<ScreenshotPicker::Window> visibleChildWindows(xcb_connection_t* c, xcb_window_t root,
                                                      xcb_window_t parent) {
  QVector<ScreenshotPicker::Window> result;
  auto tree = reply(xcb_query_tree_reply(c, xcb_query_tree(c, parent), nullptr));
  if (!tree) return result;
  auto* ids = xcb_query_tree_children(tree.get());
  for (int i = xcb_query_tree_children_length(tree.get()) - 1; i >= 0; --i) {
    auto attributes = reply(xcb_get_window_attributes_reply(
        c, xcb_get_window_attributes(c, ids[i]), nullptr));
    if (!attributes || attributes->map_state != XCB_MAP_STATE_VIEWABLE ||
        attributes->_class == XCB_WINDOW_CLASS_INPUT_ONLY) continue;
    auto r = reply(xcb_get_geometry_reply(c, xcb_get_geometry(c, ids[i]), nullptr));
    if (!r || r->width < 5 || r->height < 5) continue;
    auto pos = reply(xcb_translate_coordinates_reply(
        c, xcb_translate_coordinates(c, ids[i], root, 0, 0), nullptr));
    if (pos) result.append(ScreenshotPicker::Window{
        ids[i], QRect(pos->dst_x, pos->dst_y, r->width, r->height), {}});
  }
  return result;
}

xcb_window_t rootOf(xcb_connection_t* c, int screen) {
  if (!c || xcb_connection_has_error(c)) return XCB_WINDOW_NONE;
  auto it = xcb_setup_roots_iterator(xcb_get_setup(c));
  while (screen-- > 0 && it.rem) xcb_screen_next(&it);
  return it.rem ? it.data->root : XCB_WINDOW_NONE;
}
}  // namespace

void ScreenshotPicker::captureWindows(QScreen* screen) {
  const auto scale = screen->devicePixelRatio();
  desktop_ = QRect(desktop_.topLeft() * scale, desktop_.size() * scale);
  int index = 0;
  auto* c = xcb_connect(nullptr, &index);
  const auto root = rootOf(c, index);
  if (root) windows_ = visibleChildWindows(c, root, root);
  if (c) xcb_disconnect(c);
}

QVector<QRect> ScreenshotPicker::accessibleControls(quintptr handle, QPoint point) {
  QVector<QRect> result;
  int index = 0;
  auto* c = xcb_connect(nullptr, &index);
  const auto root = rootOf(c, index);
  for (int depth = 0; root && handle && depth < 16; ++depth) {
    const auto list = visibleChildWindows(c, root, static_cast<xcb_window_t>(handle));
    handle = 0;
    for (const auto& child : list) {
      if (!child.bounds.contains(point)) continue;
      result.append(child.bounds);
      handle = child.handle;
      break;
    }
  }
  if (c) xcb_disconnect(c);
  return result;
}
