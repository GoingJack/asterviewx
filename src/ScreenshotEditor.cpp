#include "ScreenshotEditor.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

void ScreenshotEditor::reset(QImage source, const QSize& logicalSize) {
  source_ = source.convertToFormat(QImage::Format_RGB32);
  source_.setDevicePixelRatio(1);
  rendered_ = source_;
  history_.clear();
  scaleX_ = source_.width() / qreal(std::max(1, logicalSize.width()));
  scaleY_ = source_.height() / qreal(std::max(1, logicalSize.height()));
}

QPoint ScreenshotEditor::toPixels(const QPoint& pt) const {
  return QPoint(qRound(pt.x() * scaleX_), qRound(pt.y() * scaleY_));
}

QImage ScreenshotEditor::selection(const QRect& rect) const {
  if (rect.isEmpty() || rendered_.isNull()) return {};
  const QPoint first = toPixels(rect.topLeft());
  const QPoint end = toPixels(rect.bottomRight() + QPoint(1, 1));
  const QRect area = QRect(first, end - QPoint(1, 1)).intersected(rendered_.rect());
  return area.isEmpty() ? QImage() : rendered_.copy(area);
}

void ScreenshotEditor::add(const Stroke& stroke) {
  if (stroke.tool == Select || (stroke.tool == Text && stroke.text.trimmed().isEmpty())) return;
  history_.push_back(stroke);
  draw(rendered_, stroke);
}

void ScreenshotEditor::undo() {
  if (history_.isEmpty()) return;
  history_.removeLast();
  rendered_ = source_;
  for (const auto& stroke : history_) draw(rendered_, stroke);
}

QImage ScreenshotEditor::preview(const Stroke& stroke) const {
  QImage image = rendered_;
  draw(image, stroke);
  return image;
}

void ScreenshotEditor::draw(QImage& image, const Stroke& stroke) const {
  if (image.isNull()) return;
  const QPoint first = toPixels(stroke.start);
  const QPoint last = toPixels(stroke.end);
  const qreal scale = std::max<qreal>(1, scaleX_);
  if (stroke.tool == Mosaic) {
    const QRect area = QRect(first, last).normalized().intersected(image.rect());
    if (area.isEmpty()) return;
    const int block = qRound(12 * scale);
    const QImage reduced = image.copy(area).scaled(std::max(1, area.width() / block),
                                                   std::max(1, area.height() / block),
                                                   Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(area, reduced);
    return;
  }
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing);
  const QColor accent("#ff473d");
  if (stroke.tool == Arrow) {
    const QLineF line(first, last);
    if (line.length() < 1) return;
    const QPointF unit((last.x() - first.x()) / line.length(),
                       (last.y() - first.y()) / line.length());
    const QPointF perpendicular(-unit.y(), unit.x());
    const qreal head = std::min<qreal>(16 * scale, line.length() * 0.6);
    const QPointF stem = QPointF(last) - unit * head;
    painter.setPen(QPen(accent, 3.5 * scale, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(first), stem + unit * (head / 3));
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    QPolygonF triangle;
    triangle << QPointF(last) << stem + perpendicular * head * 0.43
             << stem - perpendicular * head * 0.43;
    painter.drawPolygon(triangle);
  } else if (stroke.tool == Text) {
    QFont font = painter.font();
    font.setPixelSize(qRound(19 * scale));
    font.setBold(true);
    QPainterPath letters;
    letters.addText(first + QPoint(0, QFontMetrics(font).ascent()), font, stroke.text);
    painter.strokePath(letters,
                       QPen(Qt::white, 3 * scale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.fillPath(letters, accent);
  }
}
