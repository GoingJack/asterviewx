#include "ScreenshotEditor.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <utility>

namespace {
int valueForSize(int size, int small, int medium, int large) {
  return size <= 0 ? small : size == 1 ? medium : large;
}

QColor contrast(const QColor& color) {
  return qGray(color.rgb()) > 165 ? QColor("#171c27") : QColor(Qt::white);
}
}  // namespace

void ScreenshotEditor::reset(QImage source, const QSize& logicalSize) {
  source_ = source.convertToFormat(QImage::Format_RGB32);
  source_.setDevicePixelRatio(1);
  rendered_ = source_;
  history_.clear();
  undone_.clear();
  scaleX_ = source_.width() / qreal(std::max(1, logicalSize.width()));
  scaleY_ = source_.height() / qreal(std::max(1, logicalSize.height()));
}

QPoint ScreenshotEditor::toPixels(const QPoint& pt) const {
  return QPoint(qRound(pt.x() * scaleX_), qRound(pt.y() * scaleY_));
}

QRect ScreenshotEditor::dragRect(QPoint first, QPoint last) {
  // Keep both endpoints inclusive even for reverse drags. Qt 5 and Qt 6
  // normalize a QRect with negative width or height differently.
  return QRect(QPoint(qMin(first.x(), last.x()), qMin(first.y(), last.y())),
               QPoint(qMax(first.x(), last.x()), qMax(first.y(), last.y())));
}

QRect ScreenshotEditor::pixelRect(const QRect& rect) const {
  if (rect.isEmpty() || rendered_.isNull()) return {};
  const QPoint first = toPixels(rect.topLeft());
  const QPoint end = toPixels(rect.bottomRight() + QPoint(1, 1));
  return QRect(first, end - QPoint(1, 1)).intersected(rendered_.rect());
}

QImage ScreenshotEditor::selection(const QRect& rect) const {
  const QRect area = pixelRect(rect);
  return area.isEmpty() ? QImage() : rendered_.copy(area);
}

void ScreenshotEditor::add(Stroke stroke) {
  if (rendered_.isNull() || stroke.tool == Select ||
      (stroke.tool == Text && stroke.text.trimmed().isEmpty())) return;
  if (stroke.tool == Number) {
    const auto count = std::count_if(history_.cbegin(), history_.cend(),
                                     [](const Stroke& s) { return s.tool == Number; });
    stroke.text = QString::number(count + 1);
  }
  undone_.clear();
  history_.push_back(std::move(stroke));
  apply(history_.last());
}

void ScreenshotEditor::undo() {
  if (!canUndo()) return;
  undone_.push_back(history_.takeLast());
  rendered_ = source_;
  for (const auto& stroke : history_) apply(stroke);
}

void ScreenshotEditor::redo() {
  if (!canRedo()) return;
  history_.push_back(undone_.takeLast());
  apply(history_.last());
}

void ScreenshotEditor::apply(const Stroke& stroke) {
  // A shared undo step need not detach an untouched display's image.
  if (!stroke.clip.isEmpty() && pixelRect(stroke.clip).isEmpty()) return;
  QPainter painter(&rendered_);
  draw(painter, stroke);
}

void ScreenshotEditor::paintPreview(QPainter& painter, const Stroke& stroke) const {
  if (rendered_.isNull()) return;
  // Avoid copying the whole desktop on every mouse move.
  painter.save();
  painter.scale(1 / scaleX_, 1 / scaleY_);
  draw(painter, stroke);
  painter.restore();
}

int ScreenshotEditor::textSize(int size) {
  return valueForSize(size, 15, 20, 28);
}

void ScreenshotEditor::draw(QPainter& painter, const Stroke& stroke) const {
  const QRect bounds = stroke.clip.isEmpty() ? rendered_.rect() : pixelRect(stroke.clip);
  if (bounds.isEmpty()) return;
  painter.setClipRect(bounds, Qt::IntersectClip);
  const QPoint first = toPixels(stroke.start);
  const QPoint last = toPixels(stroke.end);
  const qreal scale = std::max<qreal>(1, scaleX_);
  const auto& style = stroke.style;
  const qreal width = valueForSize(style.size, 2, 3, 6) * scale;
  const QColor accent = style.color;
  if (stroke.tool == Mosaic || (stroke.tool == Rectangle && style.filled)) {
    // Scale both edges just like selection(): the last row/column also needs
    // to be covered on fractional and high DPI displays.
    const QRect area = pixelRect(dragRect(stroke.start, stroke.end)).intersected(bounds);
    if (area.isEmpty()) return;
    if (stroke.tool == Rectangle || style.mask == Cover) {
      // A solid fill must cover every pixel, including antialiased clip edges.
      painter.fillRect(area, stroke.tool == Rectangle ? accent : QColor("#171b24"));
      return;
    }
    const int block = qRound(valueForSize(style.size, 7, 13, 24) * scale);
    const QImage reduced = rendered_.copy(area).scaled(std::max(1, area.width() / block),
                                                       std::max(1, area.height() / block),
                                                       Qt::IgnoreAspectRatio,
                                                       Qt::SmoothTransformation);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, style.mask == Blur);
    painter.drawImage(area, reduced);
    return;
  }

  painter.setRenderHint(QPainter::Antialiasing);
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(accent, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  if (stroke.tool == Rectangle || stroke.tool == Ellipse) {
    const QRectF shape = QRectF(first, last).normalized();
    if (style.filled) {
      painter.setBrush(accent);
      painter.setPen(Qt::NoPen);
    }
    if (stroke.tool == Rectangle) painter.drawRect(shape);
    else painter.drawEllipse(shape);
  } else if (stroke.tool == Pen || stroke.tool == Highlighter) {
    if (stroke.tool == Highlighter) {
      QColor tint = accent;
      tint.setAlpha(100);
      painter.setPen(QPen(tint, valueForSize(style.size, 10, 18, 30) * scale,
                          Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    }
    QPainterPath path(first);
    for (const auto& point : stroke.points) path.lineTo(toPixels(point));
    path.lineTo(last);
    if (path.isEmpty()) painter.drawPoint(first);
    else painter.drawPath(path);
  } else if (stroke.tool == Line) {
    painter.drawLine(first, last);
  } else if (stroke.tool == Arrow) {
    const QLineF line(first, last);
    if (line.length() < 1) return;
    const QPointF unit((last.x() - first.x()) / line.length(),
                       (last.y() - first.y()) / line.length());
    const QPointF perpendicular(-unit.y(), unit.x());
    const qreal head = std::min<qreal>(width * 5.5, line.length() * 0.6);
    const QPointF stem = QPointF(last) - unit * head;
    painter.drawLine(QPointF(first), stem + unit * (head / 3));
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    QPolygonF triangle;
    triangle << QPointF(last) << stem + perpendicular * head * 0.43
             << stem - perpendicular * head * 0.43;
    painter.drawPolygon(triangle);
  } else if (stroke.tool == Text) {
    QFont font = painter.font();
    font.setPixelSize(qRound(textSize(style.size) * scale));
    font.setBold(true);
    const QFontMetrics metrics(font);
    QPainterPath letters;
    QPoint baseline = first + QPoint(0, metrics.ascent());
    for (const auto& line : stroke.text.split('\n')) {
      letters.addText(baseline, font, line);
      baseline.ry() += metrics.lineSpacing();
    }
    painter.strokePath(letters, QPen(contrast(accent), 2.5 * scale, Qt::SolidLine,
                                    Qt::RoundCap, Qt::RoundJoin));
    painter.fillPath(letters, accent);
  } else if (stroke.tool == Number) {
    const qreal diameter = valueForSize(style.size, 20, 26, 36) * scale;
    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(qRound(diameter * (stroke.text.size() > 2 ? 0.38 : 0.55)));
    painter.setFont(font);
    painter.setBrush(accent);
    painter.setPen(QPen(contrast(accent), 1.5 * scale));
    painter.drawEllipse(QPointF(first), diameter / 2, diameter / 2);
    const QRectF label(first.x() - diameter / 2, first.y() - diameter / 2, diameter, diameter);
    painter.drawText(label, Qt::AlignCenter, stroke.text);
  }
}
