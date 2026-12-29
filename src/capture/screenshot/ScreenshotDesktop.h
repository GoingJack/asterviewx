#pragma once

#include "ScreenshotEditor.h"
#include <QRegion>

class QScreen;

// Frames arrive in global coordinates. All editing and selection operations
// use a single canvas whose origin is the top-left of their bounding box.
class ScreenshotDesktop {
 public:
  struct Frame {
    QScreen* screen = nullptr;
    QRect geometry;
    QImage image;
  };

  static QVector<Frame> grab();

  // System sizes use the same units as the global screen origins. They can
  // differ from both the image pixels and the Qt widget sizes.
  bool reset(const QVector<Frame>& frames, const QVector<QSize>& systemSizes = {});
  QRect bounds() const { return bounds_; }
  int count() const { return int(tiles_.size()); }
  QRect tile(int index) const { return tiles_.at(index).rect; }
  int at(QPoint canvasPos) const;
  int containing(QRect selection) const;
  bool intersects(QRect area) const { return coverage_.intersects(area); }
  QPoint edgeCenter(QRect edge) const;
  const ScreenshotEditor& editor(int index) const { return tiles_.at(index).editor; }

  void add(const ScreenshotEditor::Stroke& stroke);
  void undo();
  void redo();
  bool canUndo() const;
  bool canRedo() const;
  void paintPreview(QPainter& painter, int index, const ScreenshotEditor::Stroke& stroke) const;

  QSize pixelSize(QRect selection) const;
  QImage selection(QRect selection) const;

 private:
  struct Tile {
    QRect rect;
    ScreenshotEditor editor;
    qreal scale = 1;
  };
  struct Crop {
    QRect area;
    QSize size;
    int index = -1;
    qreal scale = 0;
  };
  Crop crop(QRect selection) const;

  QRect bounds_;
  QRegion coverage_;
  QVector<Tile> tiles_;
};
