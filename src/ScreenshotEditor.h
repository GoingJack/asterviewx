#pragma once

#include <QColor>
#include <QImage>
#include <QPoint>
#include <QVector>

class QPainter;

enum class ScreenshotOutput { Copy, SaveAs, Pin, Ocr, Edit };

// Strokes use screen coordinates. Preview, undo and export share a single
// renderer that works in the captured image's physical pixels.
class ScreenshotEditor {
 public:
  enum Tool { Select, Rectangle, Ellipse, Line, Arrow, Pen, Highlighter, Mosaic, Text, Number };
  enum Mask { Pixelate, Blur, Cover };
  struct Style {
    QColor color = QColor("#ff5148");
    int size = 1;
    bool filled = false;
    Mask mask = Pixelate;
  };
  struct Stroke {
    Tool tool = Select;
    QPoint start;
    QPoint end;
    QString text;
    Style style;
    QVector<QPoint> points;
    QRect clip;
  };

  void reset(QImage source, const QSize& logicalSize);
  void add(Stroke stroke);
  void undo();
  void redo();
  bool canUndo() const { return !history_.isEmpty(); }
  bool canRedo() const { return !undone_.isEmpty(); }
  static QRect dragRect(QPoint first, QPoint last);
  QRect pixelRect(const QRect& logicalRect) const;
  QImage selection(const QRect& logicalRect) const;
  const QImage& image() const { return rendered_; }
  void paintPreview(QPainter& painter, const Stroke& stroke) const;
  static int textSize(int size);

 private:
  QPoint toPixels(const QPoint& point) const;
  void apply(const Stroke& stroke);
  void draw(QPainter& painter, const Stroke& stroke) const;

  QImage source_, rendered_;
  QVector<Stroke> history_, undone_;
  qreal scaleX_ = 1.0;
  qreal scaleY_ = 1.0;
};
