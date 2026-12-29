#pragma once

#include <QImage>
#include <QPainter>
#include <QWidget>

// Still frames must remain available when the GPU context is unavailable.
// Retain original pixels for export even when the viewport is scaled down.
class VideoStill final : public QWidget {
 public:
  explicit VideoStill(QWidget* parent) : QWidget(parent) {}
  void present(const QImage& image) {
    image_ = image;
    update();
  }
  void clearFrame() { present({}); }
  const QImage& image() const { return image_; }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (image_.isNull()) return;
    QRect destination(QPoint(), image_.size().scaled(size(), Qt::KeepAspectRatio));
    destination.moveCenter(rect().center());
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(destination, image_);
  }

 private:
  QImage image_;
};
