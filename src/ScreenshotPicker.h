#pragma once

#include <QObject>
#include <QRect>
#include <QTimer>
#include <QVector>

class QScreen;

// A frozen, front-to-back list from before the selection overlay is visible.
// Geometry is in native desktop coordinates until it is projected onto the shot.
class ScreenshotPicker final : public QObject {
  Q_OBJECT
 public:
  struct Window {
    quintptr handle;
    QRect bounds;
    QVector<QRect> controls;
  };

  ScreenshotPicker(QScreen* screen, QRect geometry, QSize pixels, QObject* parent);
  void track(QPointF position);
  void pause();
  void toggleWindowOnly();
  void step(int direction);
  QRect pixelRect() const;
  QRect canvasRect() const;
  bool isControl() const;
  bool windowOnly() const { return windowOnly_; }

 signals:
  void changed();

 private:
  void rebuild();
  void inspect();
  void captureWindows(QScreen* screen);
  static QVector<QRect> accessibleControls(quintptr handle, QPoint point);

  QVector<Window> windows_;
  QRect desktop_;
  QSize canvasSize_;
  QSize pixelSize_;
  QPoint point_;
  QVector<QRect> candidates_;
  int index_ = -1;
  int level_ = 0;
  bool windowOnly_ = false;
  bool busy_ = false;
  QTimer settle_;
};
