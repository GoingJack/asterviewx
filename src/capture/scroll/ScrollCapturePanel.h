#pragma once

#include "capture/screenshot/ScreenshotEditor.h"
#include "capture/screenshot/ScreenshotSize.h"
#include "ScrollCapture.h"
#include "ScrollWheel.h"

#include <QElapsedTimer>
#include <QWidget>
#include <memory>

class QLabel;
class QPushButton;
class QTimer;
class ScreenCaptureSource;
class ScrollPreview;

// Lives in the selection overlay, outside the hole that passes wheel input
// to the underlying page. Always leave a clickable finish and cancel action.
class ScrollCapturePanel final : public QWidget {
  Q_OBJECT
 public:
  explicit ScrollCapturePanel(QWidget* parent, ScreenshotSizeFormat sizeFormat = {});
  ~ScrollCapturePanel() override;
  bool place(QRect selection, bool canOverlap);
  void start(std::unique_ptr<ScreenCaptureSource> source, QImage first);
  void key(QKeyEvent* event);
  void stop();

 signals:
  void completed(const QImage& image, ScreenshotOutput output, bool incomplete);
  void cancelled();

 private:
  void refresh();
  void edit(ScrollCapture::Edit action);
  void request(ScreenshotOutput output);
  void deliver();
  void status(const QString& text, bool warning = false, const QString& shortText = {});
  void stepAutoScroll(const ScrollCapture::Progress& progress);

  QRect globalArea_;
  ScreenshotSizeFormat sizeFormat_;
  ScrollPreview* preview_;
  QLabel* title_;
  QLabel* dimensions_;
  QLabel* message_;
  QPushButton* automatic_;
  QPushButton* trimAbove_;
  QPushButton* trimBelow_;
  QPushButton* undoTrim_;
  QPushButton* copy_;
  QPushButton* close_;
  QList<QPushButton*> actions_;
  QTimer* timer_;
  ScrollCapture* capture_ = nullptr;
  int initialHeight_ = 0;
  QElapsedTimer autoClock_;
  quintptr target_ = 0;
  int lastMove_ = 0;
  ScrollPacer pacer_;
  bool finishing_ = false;
  ScreenshotOutput output_ = ScreenshotOutput::Edit;
  enum class AutoStop { None, Idle, LargeStep, Changing, Manual, Permission };
  AutoStop autoStop_ = AutoStop::None;
};
