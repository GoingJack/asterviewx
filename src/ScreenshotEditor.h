#pragma once

#include <QImage>
#include <QPoint>
#include <QVector>

// Operations are expressed in source pixels. Cropping and preview rendering
// use the same image, so display scaling never affects the exported markup.
class ScreenshotEditor {
 public:
  enum Tool { Select, Arrow, Text, Mosaic };
  struct Stroke {
    Tool tool;
    QPoint start;
    QPoint end;
    QString text;
  };

  void reset(QImage source, const QSize& logicalSize);
  void add(const Stroke& stroke);
  void undo();
  bool canUndo() const { return !history_.isEmpty(); }
  QImage selection(const QRect& logicalRect) const;
  const QImage& image() const { return rendered_; }
  QImage preview(const Stroke& stroke) const;

 private:
  QPoint toPixels(const QPoint& point) const;
  void draw(QImage& image, const Stroke& stroke) const;

  QImage source_, rendered_;
  QVector<Stroke> history_;
  qreal scaleX_ = 1.0;
  qreal scaleY_ = 1.0;
};
