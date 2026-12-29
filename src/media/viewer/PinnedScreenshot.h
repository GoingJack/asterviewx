#pragma once

#include <QImage>
#include <QWidget>

// A pin holds the original annotated pixels in memory. Zoom and opacity only
// change the view, so copying and saving never include UI chrome or scaling.
class PinnedScreenshot final : public QWidget {
  Q_OBJECT

 public:
  PinnedScreenshot(const QImage& image, const QRect& globalRect);
  static QString chooseDestination(QWidget* parent);
  static QString saveAs(QWidget* parent, const QImage& image);

 signals:
  void extractTextRequested();

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;

 private:
  void zoomAt(qreal factor, const QPoint& anchor);
  void resetView();
  void copy();

  QImage image_;
  QSize originalSize_;
  QPoint dragOffset_;
  qreal zoom_ = 1;
};
