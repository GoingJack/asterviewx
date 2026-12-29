#include "OcrOverlay.h"

#include <QGraphicsScene>
#include <QGraphicsView>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

OcrOverlay::OcrOverlay(QGraphicsView* view) : view_(view) {
  setAcceptedMouseButtons(Qt::NoButton);
  setZValue(1);
  view_->scene()->addItem(this);
  view_->viewport()->installEventFilter(this);
  view_->viewport()->setMouseTracking(true);
  hide();
}

void OcrOverlay::setPage(QSize size, int rotation) {
  setPicking(false);
  setLayout({});
  prepareGeometryChange();
  page_ = QRectF(QPointF(), rotation % 180 ? size.transposed() : size);
  setTransform(QImage::trueMatrix(QTransform().rotate(rotation),
                                  size.width(), size.height()).inverted());
  resetRegion();
  setVisible(!size.isEmpty());
}

void OcrOverlay::setLayout(const Ocr::Layout& layout) {
  layout_ = layout;
  anchor_ = -1;
  words_ = layout_.rectangles(0, layout_.text().size());
  selected_.clear();
  update();
}

void OcrOverlay::setPicking(bool enabled) {
  picking_ = enabled;
  dragging_ = false;
  anchor_ = -1;
  view_->viewport()->setCursor(enabled ? Qt::CrossCursor : Qt::OpenHandCursor);
  update();
}

void OcrOverlay::resetRegion() {
  region_ = page_.toRect();
  update();
}

void OcrOverlay::select(int start, int length, bool reveal) {
  selected_ = layout_.rectangles(start, length);
  if (reveal && !selected_.isEmpty())
    view_->ensureVisible(mapRectToScene(selected_.first()), 20, 20);
  update();
}

void OcrOverlay::paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) {
  painter->setClipRect(page_);
  if (dragging_ || region_ != page_.toRect()) {
    const QRectF region = dragging_ ? rubberBand_ : QRectF(region_);
    QPainterPath mask;
    mask.addRect(page_);
    mask.addRect(region);
    painter->fillPath(mask, QColor(8, 12, 22, 105));
    painter->setPen(QPen(QColor("#819bff"), 0, Qt::DashLine));
    painter->drawRect(region);
  }
  if (picking_) return;
  painter->setPen(QPen(QColor(75, 139, 255, 150), 0));
  for (const auto& rect : words_) painter->drawLine(rect.bottomLeft(), rect.bottomRight());
  for (const auto& rect : selected_) painter->fillRect(rect, QColor(66, 131, 255, 110));
}

bool OcrOverlay::eventFilter(QObject*, QEvent* event) {
  if (!isVisible()) return false;
  const auto type = event->type();
  if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick &&
      type != QEvent::MouseButtonRelease && type != QEvent::MouseMove) return false;

  const auto* mouse = static_cast<QMouseEvent*>(event);
  const auto point = mapFromScene(view_->mapToScene(mouse->pos()));
  if (type == QEvent::MouseMove && !mouse->buttons()) {
    if (picking_ || layout_.positionAt(point) >= 0) {
      view_->viewport()->setCursor(picking_ ? Qt::CrossCursor : Qt::IBeamCursor);
      return true;
    }
    view_->viewport()->setCursor(Qt::OpenHandCursor);
    return false;
  }
  if (type != QEvent::MouseMove && mouse->button() != Qt::LeftButton) return false;
  const bool pressed = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick;
  if (picking_) {
    if (pressed) {
      corner_ = point;
      rubberBand_ = {};
      dragging_ = true;
      view_->setFocus();
    } else if (dragging_) {
      rubberBand_ = QRectF(corner_, point).normalized().intersected(page_);
      if (type == QEvent::MouseButtonRelease) {
        dragging_ = false;
        if (rubberBand_.width() >= 4 && rubberBand_.height() >= 4) {
          region_ = rubberBand_.toAlignedRect();
          emit regionPicked();
        }
      }
    }
    update();
    return true;
  }
  if (pressed) {
    anchor_ = layout_.positionAt(point);
    if (anchor_ < 0) {
      emit selectionChanged(0, 0);
      return false;  // Dragging outside a text line still pans the image.
    }
    view_->setFocus();
    if (type == QEvent::MouseButtonDblClick) {
      const auto line = layout_.lineAt(point);
      anchor_ = -1;
      emit selectionChanged(line.first, line.first + line.second);
    } else {
      emit selectionChanged(anchor_, anchor_);
    }
    return true;
  }
  if (anchor_ < 0) return false;
  emit selectionChanged(anchor_, layout_.positionAt(point, true));
  if (type == QEvent::MouseButtonRelease) anchor_ = -1;
  return true;
}
