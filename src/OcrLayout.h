#pragma once

#include "OcrEngine.h"

#include <QPair>

namespace Ocr {

// Map between an OCR image's pixel coordinates and UTF-16 offsets in its text.
class Layout {
 public:
  Layout() = default;
  explicit Layout(const QVector<Line>& lines);

  const QString& text() const { return text_; }
  // One box per selected word, clipped to whole graphemes at either end.
  QVector<QRectF> rectangles(int start, int length) const;
  // Start a selection only over text. During a drag, snap to the nearest caret.
  int positionAt(const QPointF& point, bool nearest = false) const;
  // Double-click selection as {start, length}, or {-1, 0} outside the lines.
  QPair<int, int> lineAt(const QPointF& point) const;

 private:
  struct Caret {
    int offset;
    qreal x;
  };
  struct Span {
    QRectF bounds;
    QVector<Caret> carets;
  };
  struct Row {
    QRectF bounds;
    QVector<Span> spans;
    int start() const { return spans.first().carets.first().offset; }
    int end() const { return spans.last().carets.last().offset; }
  };
  const Row* rowAt(const QPointF& point, bool nearest) const;

  QString text_;
  QVector<Row> rows_;
};

}  // namespace Ocr
