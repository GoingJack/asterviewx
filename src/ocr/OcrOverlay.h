#pragma once

#include "OcrLayout.h"

#include <QGraphicsObject>

class QGraphicsView;

// The item lives in the rotated image's pixel space. Its inverse rotation
// cancels the view's rotation, leaving zoom and panning to QGraphicsView.
class OcrOverlay final : public QGraphicsObject {
  Q_OBJECT

 public:
  explicit OcrOverlay(QGraphicsView* view);
  QRectF boundingRect() const override { return page_; }
  void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override;
  void setPage(QSize size, int rotation);
  void setLayout(const Ocr::Layout& layout);
  void select(int start, int length, bool reveal = false);
  void setPicking(bool enabled);
  QRect region() const { return region_; }
  void resetRegion();

 signals:
  void selectionChanged(int anchor, int position);
  void regionPicked();

 protected:
  bool eventFilter(QObject* object, QEvent* event) override;

 private:
  QGraphicsView* view_;
  Ocr::Layout layout_;
  QRectF page_;
  QRect region_;
  QVector<QRectF> words_;
  QVector<QRectF> selected_;
  int anchor_ = -1;
  bool picking_ = false;
  bool dragging_ = false;
  QPointF corner_;
  QRectF rubberBand_;
};
