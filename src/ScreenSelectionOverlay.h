#pragma once

#include "ScreenRecordOptions.h"
#include "ScreenshotEditor.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>

class GlobalShortcut;
class QButtonGroup;
class QLabel;
class QPushButton;
class QScreen;
class QTimer;

class ScreenSelectionOverlay final : public QWidget {
  Q_OBJECT

 public:
  enum class Mode { Recording, Screenshot };

  explicit ScreenSelectionOverlay(QWidget* parent = nullptr);
  ~ScreenSelectionOverlay() override;
  void begin(const ScreenRecordOptions& options);
  void beginScreenshot(QScreen* screen, const QImage& source);
  void setPaused(bool paused);
  WId toolbarId() const { return toolbarWindow_->winId(); }
  void setStarting(bool starting);
  void setRecording(bool recording);

 signals:
  void recordingRequested(QScreen* screen, const QRect& screenRect,
                          const ScreenRecordOptions& options);
  void screenshotRequested(const QImage& image);
  void pauseRequested(bool paused);
  void stopRequested();
  void cancelled();

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void closeEvent(QCloseEvent* event) override;

 private:
  enum class DragMode {
    None,
    Move,
    Top,
    Bottom,
    Left,
    Right,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight
  };
  QRect selection() const;
  void updateSelection(const QRect& rect);
  void updateToolbar();
  void finishScreenshot();
  void undo();
  void startCountdown();
  void completeCountdown();
  void cancel();
  DragMode hitTest(const QPoint& point) const;
  QRect resizedSelection(const QPoint& point) const;

  QPointer<QScreen> targetScreen_;
#if defined(Q_OS_LINUX) || defined(Q_OS_WIN)
  GlobalShortcut* stopShortcut_ = nullptr;
  GlobalShortcut* pauseShortcut_ = nullptr;
  bool hideToolbar_ = false;
#endif
  bool hideMask_ = false;
  ScreenRecordOptions options_;
  Mode mode_ = Mode::Recording;
  ScreenshotEditor editor_;
  ScreenshotEditor::Stroke stroke_{ScreenshotEditor::Select, {}, {}, {}};
  bool drawing_ = false;
  bool paused_ = false;
  qint64 elapsedMs_ = 0;
  QWidget* tools_ = nullptr;
  QButtonGroup* toolGroup_ = nullptr;
  QPushButton* pauseButton_ = nullptr;
  QPushButton* undoButton_ = nullptr;
  QRect selection_;
  QPoint origin_;
  QRect dragStartSelection_;
  DragMode dragMode_ = DragMode::None;
  bool selecting_ = false;
  bool starting_ = false;
  bool recording_ = false;
  int countdownValue_ = 0;
  QLabel* sizeLabel_ = nullptr;
  QWidget* toolbar_ = nullptr;
  QWidget* toolbarWindow_ = nullptr;
  QLabel* durationLabel_ = nullptr;
  QPushButton* actionButton_ = nullptr;
  QPushButton* cancelButton_ = nullptr;
  QTimer* countdownTimer_ = nullptr;
  QTimer* durationTimer_ = nullptr;
  QElapsedTimer duration_;
  bool limitReached_ = false;
};
