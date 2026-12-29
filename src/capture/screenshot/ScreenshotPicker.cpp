#include "ScreenshotPicker.h"

#include <QScreen>
#include <QThread>

#include <algorithm>
#include <memory>

namespace {
QRect project(const QRect& r, const QSize& from, const QSize& to) {
  if (r.isEmpty() || from.isEmpty() || to.isEmpty()) return {};
  const auto x = [&](int value) { return qRound(qreal(value) * to.width() / from.width()); };
  const auto y = [&](int value) { return qRound(qreal(value) * to.height() / from.height()); };
  return QRect(QPoint(x(r.left()), y(r.top())),
               QPoint(x(r.right() + 1) - 1, y(r.bottom() + 1) - 1));
}
}  // namespace

ScreenshotPicker::ScreenshotPicker(QScreen* screen, QRect geometry, QSize pixels, QObject* parent)
    : QObject(parent), desktop_(geometry), canvasSize_(geometry.size()), pixelSize_(pixels) {
  captureWindows(screen);
  settle_.setInterval(55);
  settle_.setSingleShot(true);
  connect(&settle_, &QTimer::timeout, this, &ScreenshotPicker::inspect);
}

void ScreenshotPicker::pause() {
  settle_.stop();
  index_ = -1;
  candidates_.clear();
}

void ScreenshotPicker::track(QPointF position) {
  const auto old = pixelRect();
  const bool control = isControl();
  const QPoint next = desktop_.topLeft() +
      QPoint(int(position.x() * desktop_.width() / canvasSize_.width()),
             int(position.y() * desktop_.height() / canvasSize_.height()));
  if (index_ >= 0 && point_ == next) return;
  point_ = next;
  index_ = -1;
  for (int i = 0; i < windows_.size(); ++i) {
    if (windows_[i].bounds.contains(point_)) {
      index_ = i;
      break;
    }
  }
  rebuild();
  if (index_ >= 0 && !windowOnly_) settle_.start();
  if (pixelRect() != old || isControl() != control) emit changed();
}

void ScreenshotPicker::rebuild() {
  candidates_.clear();
  level_ = 0;
  if (index_ < 0) return;
  const auto& window = windows_[index_];
  const QRect frame = window.bounds.intersected(desktop_);
  for (const auto& candidate : window.controls) {
    if (!candidate.contains(point_)) continue;
    const auto rect = candidate.intersected(frame);
    if (rect.width() < 5 || rect.height() < 5 || rect == frame || candidates_.contains(rect)) continue;
    candidates_.append(rect);
  }
  std::sort(candidates_.begin(), candidates_.end(), [](const QRect& a, const QRect& b) {
    return qint64(a.width()) * a.height() < qint64(b.width()) * b.height();
  });
  candidates_.append(frame);
  if (windowOnly_) level_ = candidates_.size() - 1;
}

QRect ScreenshotPicker::pixelRect() const {
  if (candidates_.isEmpty()) return {};
  return project(candidates_[level_].translated(-desktop_.topLeft()), desktop_.size(), pixelSize_);
}

QRect ScreenshotPicker::canvasRect() const {
  return project(pixelRect(), pixelSize_, canvasSize_);
}

bool ScreenshotPicker::isControl() const {
  return !candidates_.isEmpty() && level_ < candidates_.size() - 1;
}

void ScreenshotPicker::toggleWindowOnly() {
  windowOnly_ = !windowOnly_;
  rebuild();
  if (!windowOnly_ && index_ >= 0) settle_.start();
  else settle_.stop();
  emit changed();
}

void ScreenshotPicker::step(int direction) {
  if (candidates_.isEmpty()) return;
  windowOnly_ = false;
  settle_.stop();
  level_ = qBound(0, level_ + direction, int(candidates_.size()) - 1);
  emit changed();
}

void ScreenshotPicker::inspect() {
  if (index_ < 0 || windowOnly_ || busy_) return;
  const int target = index_;
  const auto handle = windows_[target].handle;
  if (!handle) return;
  // Some accessibility providers are slow or run out of process. Never call
  // these on the GUI thread or wait for them when the user clicks or cancels.
  const QPoint point = point_;
  auto result = std::make_shared<QVector<QRect>>();
  auto* thread = QThread::create([handle, point, result] {
    *result = accessibleControls(handle, point);
  });
  busy_ = true;
  connect(thread, &QThread::finished, thread, &QObject::deleteLater);
  connect(thread, &QThread::finished, this, [this, target, point, result] {
    busy_ = false;
    auto& controls = windows_[target].controls;
    for (const auto& rect : *result)
      if (!controls.contains(rect) && controls.size() < 2048) controls.append(rect);
    if (index_ < 0 || windowOnly_) return;
    if (index_ != target || point_ != point) {
      settle_.start();
      return;
    }
    const auto old = pixelRect();
    if (level_ == 0) rebuild();
    if (pixelRect() != old) emit changed();
  });
  thread->start();
}
