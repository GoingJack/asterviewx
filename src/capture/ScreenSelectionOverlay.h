#pragma once

#include "capture/source/ScreenRecordOptions.h"
#include "capture/screenshot/ScreenshotDesktop.h"
#include "capture/screenshot/ScreenshotEditor.h"
#include "capture/screenshot/ScreenshotSize.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>
#include <functional>
#include <memory>

class GlobalShortcut;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QScreen;
class QScrollBar;
class ScreenCaptureSource;
class ScrollCapturePanel;
class ScreenshotLoupe;
class ScreenshotPicker;
class ScreenshotToolbar;
class QTimer;

class ScreenSelectionOverlay final : public QWidget {
  Q_OBJECT

 public:
  enum class Mode { Recording, Screenshot };

  explicit ScreenSelectionOverlay(QWidget* parent = nullptr);
  ~ScreenSelectionOverlay() override;
  void begin(const ScreenRecordOptions& options);
  void beginScreenshot(QScreen* screen, const QImage& source, bool detectRegions = true,
                       ScreenshotUnit unit = ScreenshotUnit::Points);
  void beginDesktopScreenshot(QVector<ScreenshotDesktop::Frame> frames,
                              bool detectRegions = true, ScreenshotUnit unit = ScreenshotUnit::Points);
  bool isLongScreenshot() const { return reviewScroll_ != nullptr; }
  void setPaused(bool paused);
  WId toolbarId() const { return toolbarWindow_->winId(); }
  void setStarting(bool starting);
  void setRecording(bool recording);

 signals:
  void recordingRequested(QScreen* screen, const QRect& screenRect,
                          const ScreenRecordOptions& options);
  void screenshotRequested(const QImage& image);
  void screenshotOcrRequested(const QImage& image);
  void screenshotSaveAsRequested(const QImage& image);
  void screenshotPinRequested(const QImage& image, const QRect& globalRect);
  void colorPicked(const QString& hex);
  void pauseRequested(bool paused);
  void stopRequested();
  void cancelled();

 protected:
  bool event(QEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  friend class DesktopTests;
  friend class ScrollTests;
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
  void updateSelection(const QRect& rect, const QRect& exactPixels = {});
  void updateHover(QPointF position);
  void refreshCandidate();
  void paintCanvas(QWidget* view, int index);
  void updateCanvas();
  void setCanvasCursor(Qt::CursorShape shape);
  void releaseCanvasMouse();
  void resetDesktop();
  void useSingleScreen(int index);
  bool surfaceEvent(QWidget* window, QEvent* event);
  QPointF pointerPosition(const QMouseEvent* event);
  QPointF desktopPosition(QPointF global);
  QPoint canvasPoint(QPointF position) const;
  int surfaceAt(QPoint global) const;
  QPoint globalOrigin(int index) const;
  QRect localRect(int index, QRect canvasArea) const;
  QRect pickerRect() const;
  int selectionSurface() const;
  void moveScreenshotToolbar(QPoint globalPointer);
  void placeSizeLabel();
  QWidget* surfaceWindow(int index);
  void addStroke();
  QImage selectedImage() const;
  QSize selectedPixels() const;
  void updateToolbar();
  using Output = ScreenshotOutput;
  void finishScreenshot(Output output = Output::Copy);
  void startScrolling();
  void beginScrolling(std::unique_ptr<ScreenCaptureSource> source, bool canOverlap);
  void reviewScroll(const QImage& image, Output output, bool incomplete);
  void resetScrolling();
  QRect canvasRect() const;
  QPoint canvasOrigin() const;
  QRect reviewViewport() const;
  void paintReview(QPainter& p);
  void layoutReview();
  void panReview();
  void startStroke(const QPoint& position);
  void updateStroke(const QPoint& position, Qt::KeyboardModifiers modifiers);
  void layoutText();
  void finishText(bool commit);
  void updateHistory();
  void undo();
  void redo();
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
  struct Surface {
    QPointer<QScreen> screen;
    QWidget* window;
    QRect geometry;
    QSizeF imageSize;
    ScreenshotPicker* picker;
  };
  QVector<Surface> surfaces_;
  ScreenshotDesktop desktop_;
  int activeSurface_ = 0;
  int toolbarSurface_ = -1;
  int textSurface_ = 0;
  ScreenshotSizeFormat sizeFormat_;
  ScreenshotEditor::Stroke stroke_;
  ScreenshotToolbar* screenshotTools_ = nullptr;
#ifdef Q_OS_MACOS
  std::function<void()> restoreFocus_;
  QRect scrollScreen_;
  QList<QWidget*> scrollShades_;
#endif
  ScrollCapturePanel* scrollPanel_ = nullptr;
  QScrollBar* reviewScroll_ = nullptr;
  QTimer* reviewPan_ = nullptr;
  QPoint reviewPointer_;
  QSize reviewSize_;
  bool reviewIncomplete_ = false;
  ScreenshotLoupe* loupe_ = nullptr;
  ScreenshotPicker* picker_ = nullptr;
  QRect hoverRect_;
  QPointF hoverPosition_;
  QRect pendingRect_;
  QRect pendingPixels_;
  QRect selectionPixels_;
  QPlainTextEdit* textEdit_ = nullptr;
  QPoint textOrigin_;
  bool drawing_ = false;
  bool paused_ = false;
  qint64 elapsedMs_ = 0;
  QPushButton* pauseButton_ = nullptr;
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
