#include "ScreenshotDesktop.h"

#include <QCursor>
#include <QGuiApplication>
#include <QPainter>
#include <QPixmap>
#include <QScreen>

#include <limits>
#include <utility>

namespace {
using Stroke = ScreenshotEditor::Stroke;

// Qt can scale a screen's dimensions while retaining the system origin.
// Follow actual shared edges from the primary display to avoid false gaps.
void joinAdjacentScreens(const QVector<QRect>& physical, QVector<QRect>& layout) {
  int primary = 0;
  QVector<QRect> edges;
  for (int i = 0; i < physical.size(); ++i) {
    if (physical[i].topLeft().isNull()) primary = i;
    // Include the far boundaries so touching screens share a line, with
    // both endpoints. QRect normally stops one pixel before each boundary.
    edges.append(physical[i].adjusted(0, 0, 1, 1));
  }

  QVector<int> placed{primary};
  for (int next = 0; next < placed.size(); ++next) {
    const int i = placed[next];
    for (int j = 0; j < physical.size(); ++j) {
      if (placed.contains(j)) continue;
      const auto edge = edges[i].intersected(edges[j]);
      if (edge.isEmpty() || edge.size() == QSize(1, 1) || physical[i].intersects(physical[j])) continue;
      // Anchor a T junction at the point shared by all three displays.
      // Aligning each pair from its own start can split the other seam.
      auto anchor = edge.topLeft();
      for (int k = 0; k < edges.size(); ++k) {
        if (k != i && k != j && edges[k].contains(edge.bottomRight())) {
          anchor = edge.bottomRight();
          break;
        }
      }
      const auto local = [&](int k) {
        const auto offset = anchor - physical[k].topLeft();
        return QPoint(qRound(qreal(offset.x()) * layout[k].width() / physical[k].width()),
                      qRound(qreal(offset.y()) * layout[k].height() / physical[k].height()));
      };
      layout[j].moveTopLeft(layout[i].topLeft() + local(i) - local(j));
      placed.append(j);
    }
  }
}

QRect affectedArea(const Stroke& stroke, QRect bounds) {
  if (!stroke.clip.isEmpty()) bounds &= stroke.clip;
  // Text can extend beyond both drag points. Its clip is the only reliable
  // estimate without laying out the glyphs with the destination font.
  if (stroke.tool == ScreenshotEditor::Text) return bounds;
  QRect area = ScreenshotEditor::dragRect(stroke.start, stroke.end);
  for (const auto& point : stroke.points) area |= QRect(point, QSize(1, 1));
  if (stroke.tool != ScreenshotEditor::Mosaic &&
      !(stroke.tool == ScreenshotEditor::Rectangle && stroke.style.filled)) {
    // Include arrowheads, marker radii, thick pen caps and antialiasing.
    constexpr int margin = 24;
    area.adjust(-margin, -margin, margin, margin);
  }
  return area.intersected(bounds);
}

Stroke localStroke(Stroke stroke, QPoint origin) {
  if (!origin.isNull()) {
    stroke.start -= origin;
    stroke.end -= origin;
    if (!stroke.clip.isEmpty()) stroke.clip.translate(-origin);
    for (auto& point : stroke.points) point -= origin;
  }
  return stroke;
}

// Round each shared edge once in the output coordinate system. Rounding
// individual widths can leave a one-pixel seam at fractional scale factors.
QRect scaledRect(QRect rect, qreal scale) {
  const QPoint first = rect.topLeft() * scale;
  const QPoint end = (rect.bottomRight() + QPoint(1, 1)) * scale;
  return QRect(first, end - QPoint(1, 1));
}
}  // namespace

QVector<ScreenshotDesktop::Frame> ScreenshotDesktop::grab() {
  QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
  if (!screen) screen = QGuiApplication::primaryScreen();
  if (!screen) return {};
  QVector<Frame> frames;
  auto screens = screen->virtualSiblings();
  screens.removeAll(screen);
  screens.prepend(screen);
  // Freeze every display before showing any of the selection windows.
  QList<QPoint> origins;
  for (auto* display : screens) {
    const auto bounds = display->geometry();
    if (origins.contains(bounds.topLeft())) continue;  // Mirrored displays.
    origins.append(bounds.topLeft());
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    // Qt 5 Cocoa grabs the entire virtual desktop without bounds. Its
    // offscreen plugin needs a bounded rectangle to find the backing store.
    const auto platform = QGuiApplication::platformName();
    const auto shot = platform == "cocoa" || platform == "offscreen"
        ? display->grabWindow(0, bounds.x(), bounds.y(), bounds.width(), bounds.height())
        : display->grabWindow(0);
#else
    const auto shot = display->grabWindow(0);
#endif
    if (shot.isNull()) return {};
    frames.append(Frame{display, bounds, shot.toImage()});
  }
  return frames;
}

bool ScreenshotDesktop::reset(const QVector<Frame>& frames, const QVector<QSize>& systemSizes) {
  tiles_.clear();
  bounds_ = {};
  coverage_ = {};
  if (frames.isEmpty()) return false;

  QVector<QRect> layout;
  for (const auto& frame : frames) {
    if (frame.geometry.isEmpty() || frame.image.isNull()) return false;
    layout.append(frame.geometry);
  }
  if (!systemSizes.isEmpty()) {
    if (systemSizes.size() != layout.size()) return false;
    auto native = layout;
    for (int i = 0; i < native.size(); ++i) {
      if (systemSizes[i].isEmpty()) return false;
      native[i].setSize(systemSizes[i]);
    }
    if (native != layout) joinAdjacentScreens(native, layout);
  }
  QRect desktop;
  for (const auto& area : layout) desktop |= area;
  if (qint64(desktop.right()) - desktop.left() >= std::numeric_limits<int>::max() ||
      qint64(desktop.bottom()) - desktop.top() >= std::numeric_limits<int>::max()) return false;

  tiles_.reserve(frames.size());
  for (int i = 0; i < frames.size(); ++i) {
    Tile tile;
    tile.rect = layout[i].translated(-desktop.topLeft());
    const auto& image = frames[i].image;
    // The editor strips the DPR so its crops use native pixels. Keep the
    // original scale for compositing: logical screen sizes are rounded.
    tile.scale = image.devicePixelRatio();
    if (image.size() / tile.scale != tile.rect.size()) {
      // Frames supplied without scale metadata still have a known canvas.
      tile.scale = qMax(qreal(image.width()) / tile.rect.width(),
                        qreal(image.height()) / tile.rect.height());
    }
    tile.editor.reset(image, tile.rect.size());
    if (tile.editor.image().isNull()) {
      tiles_.clear();
      coverage_ = {};
      return false;
    }
    coverage_ += tile.rect;
    tiles_.push_back(std::move(tile));
  }
  bounds_ = QRect(QPoint(), desktop.size());
  return true;
}

int ScreenshotDesktop::at(QPoint canvasPos) const {
  for (int i = 0; i < count(); ++i)
    if (tile(i).contains(canvasPos)) return i;
  return -1;
}

int ScreenshotDesktop::containing(QRect selection) const {
  if (selection.isEmpty()) return -1;
  for (int i = 0; i < count(); ++i)
    if (tile(i).contains(selection)) return i;
  return -1;
}

QPoint ScreenshotDesktop::edgeCenter(QRect edge) const {
  if (tiles_.isEmpty()) return edge.center();
  // Offset displays can leave the mathematical midpoint outside the desktop.
  // The edge is one point thick, so each region rectangle is a visible run.
  const auto visible = coverage_.intersected(edge);
  QRect longest;
  for (const auto& part : visible) {
    if (part.width() + part.height() > longest.width() + longest.height()) longest = part;
  }
  return longest.isEmpty() ? edge.center() : longest.center();
}

void ScreenshotDesktop::add(const Stroke& stroke) {
  const QRect affected = affectedArea(stroke, bounds_);
  if (affected.isEmpty()) return;
  for (auto& tile : tiles_) {
    if (affected.intersects(tile.rect)) {
      tile.editor.add(localStroke(stroke, tile.rect.topLeft()));
    } else {
      // Keep undo and automatic numbering in lockstep without rendering or
      // copying the untouched screen. An empty clip means unrestricted.
      Stroke skipped;
      skipped.tool = stroke.tool;
      skipped.text = stroke.text;
      skipped.clip = QRect(-1, -1, 1, 1);
      tile.editor.add(std::move(skipped));
    }
  }
}

void ScreenshotDesktop::undo() {
  for (auto& tile : tiles_) tile.editor.undo();
}

void ScreenshotDesktop::redo() {
  for (auto& tile : tiles_) tile.editor.redo();
}

bool ScreenshotDesktop::canUndo() const {
  return !tiles_.isEmpty() && editor(0).canUndo();
}

bool ScreenshotDesktop::canRedo() const {
  return !tiles_.isEmpty() && editor(0).canRedo();
}

void ScreenshotDesktop::paintPreview(QPainter& painter, int index, const Stroke& stroke) const {
  if (!affectedArea(stroke, bounds_).intersects(tile(index))) return;
  editor(index).paintPreview(painter, localStroke(stroke, tile(index).topLeft()));
}

ScreenshotDesktop::Crop ScreenshotDesktop::crop(QRect selection) const {
  if (selection.isEmpty()) return {};
  selection &= bounds_;
  if (selection.isEmpty()) return {};
  const int index = containing(selection);
  if (index >= 0) {
    const QRect local = selection.translated(-tile(index).topLeft());
    return {selection, editor(index).pixelRect(local).size(), index};
  }

  qreal scale = 0;
  for (const auto& tile : tiles_)
    if (selection.intersects(tile.rect)) scale = qMax(scale, tile.scale);
  if (!scale) return {};
  // Keep raster coordinates in QPainter's supported range and limit the
  // composite to 512 MiB, even if screens are very far apart.
  constexpr int maxAxis = 32767;
  constexpr qint64 maxPixels = 128LL * 1024 * 1024;
  if (selection.width() * scale > maxAxis || selection.height() * scale > maxAxis) return {};
  const QSize size = scaledRect(QRect(QPoint(), selection.size()), scale).size();
  if (size.isEmpty() || qint64(size.width()) * size.height() > maxPixels) return {};
  return {selection, size, -1, scale};
}

QSize ScreenshotDesktop::pixelSize(QRect selection) const {
  return crop(selection).size;
}

QImage ScreenshotDesktop::selection(QRect selection) const {
  const Crop output = crop(selection);
  if (output.size.isEmpty()) return {};
  if (output.index >= 0) {
    const auto& screen = editor(output.index);
    const QRect local = output.area.translated(-tile(output.index).topLeft());
    if (output.size == screen.image().size()) return screen.image();
    return screen.selection(local);
  }

  QImage image(output.size, QImage::Format_RGB32);
  if (image.isNull()) return {};
  image.fill(Qt::black);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  for (const auto& tile : tiles_) {
    const QRect part = tile.rect.intersected(output.area);
    if (part.isEmpty()) continue;
    const QRect src = tile.editor.pixelRect(part.translated(-tile.rect.topLeft()));
    const QRect dst = scaledRect(part.translated(-output.area.topLeft()), output.scale);
    if (!src.isEmpty() && !dst.isEmpty()) painter.drawImage(dst, tile.editor.image(), src);
  }
  return image;
}
