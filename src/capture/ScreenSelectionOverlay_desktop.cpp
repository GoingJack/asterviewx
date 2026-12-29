#include "ScreenSelectionOverlay.h"

#include "capture/screenshot/ScreenshotPicker.h"
#include "capture/screenshot/ScreenshotToolbar.h"

#include <QCloseEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QScreen>
#include <QWheelEvent>
#include <QWindow>
#include <tuple>

// Qt keeps the mouse grab on the window where a drag began. Its local
// coordinates can have the wrong scale once the pointer crosses a display.
QPointF ScreenSelectionOverlay::pointerPosition(const QMouseEvent* event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  if (surfaces_.isEmpty()) return event->position();
  return desktopPosition(event->globalPosition());
#else
  if (surfaces_.isEmpty()) return event->localPos();
  return desktopPosition(event->screenPos());
#endif
}

QPoint ScreenSelectionOverlay::globalOrigin(int index) const {
  return surfaces_[index].geometry.topLeft() - desktop_.tile(index).topLeft();
}

int ScreenSelectionOverlay::surfaceAt(QPoint global) const {
  // At 200% the last native pixel (1919) can arrive as logical 960.
  // Prefer an actual neighbour, then recover the rounded edge in a DPI gap.
  int edge = -1;
  for (int i = 0; i < surfaces_.size(); ++i) {
    const auto& rect = surfaces_[i].geometry;
    if (rect.contains(global)) return i;
    if (rect.adjusted(0, 0, 1, 1).contains(global)) edge = i;
  }
  return edge;
}

QPointF ScreenSelectionOverlay::desktopPosition(QPointF global) {
  const int index = surfaceAt(global.toPoint());
  if (index >= 0 && index != activeSurface_) {
    const bool windowOnly = picker_ && picker_->windowOnly();
    if (picker_) picker_->pause();
    activeSurface_ = index;
    picker_ = surfaces_[index].picker;
    if (picker_ && picker_->windowOnly() != windowOnly) picker_->toggleWindowOnly();
    refreshCandidate();
  }
  return global - globalOrigin(activeSurface_);
}

QPoint ScreenSelectionOverlay::canvasPoint(QPointF position) const {
  // Preserve fractional positions for the loupe. Only the integer selection
  // and annotation endpoints must be inside the active display.
  const auto point = position.toPoint();
  if (surfaces_.isEmpty()) return point - canvasOrigin();
  const auto tile = desktop_.tile(activeSurface_);
  return {qBound(tile.left(), point.x(), tile.right()), qBound(tile.top(), point.y(), tile.bottom())};
}

QRect ScreenSelectionOverlay::localRect(int index, QRect area) const {
  return surfaces_.isEmpty() ? area : area.translated(-desktop_.tile(index).topLeft());
}

QRect ScreenSelectionOverlay::pickerRect() const {
  if (!picker_) return {};
  QRect area = picker_->canvasRect();
  if (!surfaces_.isEmpty()) area.translate(desktop_.tile(activeSurface_).topLeft());
  return area;
}

// Prefer space outside the selection, then the bottom right corner. If that
// corner is in a gap, use the largest visible part with room for the toolbar.
int ScreenSelectionOverlay::selectionSurface() const {
  if (surfaces_.isEmpty()) return 0;
  const int corner = desktop_.at(selection_.bottomRight());
  int best = activeSurface_;
  std::tuple<bool, bool, qint64> bestRank{};
  for (int i = 0; i < desktop_.count(); ++i) {
    const auto part = selection_.intersected(desktop_.tile(i));
    if (part.isEmpty()) continue;
    const auto bounds = surfaces_[i].window->contentsRect();
    const bool room = screenshotTools_->fitsOutside(localRect(i, part), bounds);
    const auto rank = std::make_tuple(room, i == corner, qint64(part.width()) * part.height());
    if (rank > bestRank) {
      bestRank = rank;
      best = i;
    }
  }
  return best;
}

QWidget* ScreenSelectionOverlay::surfaceWindow(int index) {
  return surfaces_.isEmpty() ? this : surfaces_[index].window;
}

void ScreenSelectionOverlay::moveScreenshotToolbar(QPoint pointer) {
  auto* view = screenshotTools_->parentWidget();
  const int i = surfaceAt(pointer);
  if (i >= 0) {
    toolbarSurface_ = i;
    if (view != surfaceWindow(i)) {
      view = surfaceWindow(i);
      screenshotTools_->setParent(view);
      screenshotTools_->place(localRect(i, selection_));
    }
  }
  screenshotTools_->dragTo(pointer - view->geometry().topLeft());
  if (!reviewScroll_) placeSizeLabel();
}

void ScreenSelectionOverlay::placeSizeLabel() {
  int index = desktop_.at(selection_.topLeft());
  if (index < 0) index = selectionSurface();
  auto* view = surfaceWindow(index);
  sizeLabel_->setParent(view);
  sizeLabel_->adjustSize();
  sizeLabel_->show();
  const auto area = localRect(index, selection_).intersected(view->rect());
  const auto bounds = view->contentsRect().adjusted(4, 4, -4, -4);
  const auto bar = !screenshotTools_->isHidden() && screenshotTools_->parentWidget() == view
                       ? screenshotTools_->geometry() : QRect();
  const QSize size = sizeLabel_->size();
  const int x = qBound(bounds.left(), area.left(), qMax(bounds.left(), bounds.right() + 1 - size.width()));
  const int y = qBound(bounds.top(), area.top(), qMax(bounds.top(), bounds.bottom() + 1 - size.height()));
  // The toolbar may flip above the selection or expand after a tool change.
  // Prefer the nearest unobstructed position outside the selected pixels.
  const QPoint above(x, area.top() - size.height() - 8);
  const QPoint aboveBar(x, bar.top() - size.height() - 8);
  const QPoint left(area.left() - size.width() - 8, y);
  const QPoint right(area.right() + 9, y);
  const QPoint below(x, area.bottom() + 9);
  for (const auto& point : {above, aboveBar, left, right, below}) {
    const QRect candidate(point, size);
    if (!bounds.contains(candidate) || candidate.intersects(bar) || candidate.intersects(area)) continue;
    sizeLabel_->move(point);
    return;
  }
  // Full-screen selections leave no outside space.
  const int inset = bounds.top() + 4;
  const bool overlap = bar.intersects(QRect(QPoint(x, inset), size));
  sizeLabel_->move(x, overlap ? bounds.bottom() - size.height() - 3 : inset);
}

void ScreenSelectionOverlay::setCanvasCursor(Qt::CursorShape shape) {
  setCursor(shape);
  for (int i = 1; i < surfaces_.size(); ++i) surfaces_[i].window->setCursor(shape);
}

void ScreenSelectionOverlay::releaseCanvasMouse() {
  auto* grabber = mouseGrabber();
  if (!grabber) return;
  if (grabber == this) return releaseMouse();
  for (const auto& surface : surfaces_) {
    if (surface.window == grabber) return grabber->releaseMouse();
  }
}

void ScreenSelectionOverlay::updateCanvas() {
  update();
  for (int i = 1; i < surfaces_.size(); ++i) surfaces_[i].window->update();
}

bool ScreenSelectionOverlay::surfaceEvent(QWidget* window, QEvent* event) {
  switch (event->type()) {
    case QEvent::Paint:
      paintCanvas(window, window->property("surfaceIndex").toInt());
      break;
    case QEvent::MouseButtonPress:
      mousePressEvent(static_cast<QMouseEvent*>(event));
      break;
    case QEvent::MouseMove:
      mouseMoveEvent(static_cast<QMouseEvent*>(event));
      break;
    case QEvent::MouseButtonRelease:
      mouseReleaseEvent(static_cast<QMouseEvent*>(event));
      break;
    case QEvent::MouseButtonDblClick:
      mouseDoubleClickEvent(static_cast<QMouseEvent*>(event));
      break;
    case QEvent::Wheel:
      wheelEvent(static_cast<QWheelEvent*>(event));
      break;
    case QEvent::KeyPress:
      return this->event(event);
    case QEvent::Close:
      closeEvent(static_cast<QCloseEvent*>(event));
      break;
    default:
      return false;
  }
  return true;
}

void ScreenSelectionOverlay::addStroke() {
  if (surfaces_.isEmpty()) editor_.add(stroke_);
  else desktop_.add(stroke_);
}

QSize ScreenSelectionOverlay::selectedPixels() const {
  if (!selectionPixels_.isEmpty()) return selectionPixels_.size();
  return surfaces_.isEmpty() ? editor_.pixelRect(selection_).size() : desktop_.pixelSize(selection_);
}

QImage ScreenSelectionOverlay::selectedImage() const {
  if (!surfaces_.isEmpty() && selectionPixels_.isEmpty()) return desktop_.selection(selection_);

  // The picker can resolve native pixel boundaries between logical points.
  const int index = desktop_.containing(selection_);
  const auto& editor = index < 0 ? editor_ : desktop_.editor(index);
  const auto pixels = selectionPixels_.isEmpty() ? editor.pixelRect(selection_) : selectionPixels_;
  if (pixels.isEmpty()) return {};
  return pixels == editor.image().rect() ? editor.image() : editor.image().copy(pixels);
}

// The live scrolling backend takes coordinates relative to a single screen.
void ScreenSelectionOverlay::useSingleScreen(int index) {
  targetScreen_ = surfaces_[index].screen;
  const auto geometry = surfaces_[index].geometry;
  const auto margins = surfaceWindow(index)->contentsMargins();
  selection_ = localRect(index, selection_);
  editor_ = desktop_.editor(index);
  const auto pixels = editor_.image().size();
  const auto size = desktop_.tile(index).size();
  sizeFormat_.pixelsPerPoint = {qreal(pixels.width()) / size.width(), qreal(pixels.height()) / size.height()};
  resetDesktop();
  setContentsMargins(margins);
  windowHandle()->setScreen(targetScreen_);
  setGeometry(geometry);
  updateSelection(selection_, selectionPixels_);
}
