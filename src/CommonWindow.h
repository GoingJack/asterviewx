#pragma once

#include <QMainWindow>
#include <QPoint>

class QLabel;
class QPushButton;
class QVBoxLayout;
class QResizeEvent;

// Reusable top-level window shell. It owns the frameless title bar and window
// interactions while derived windows only provide their content widget.
class CommonWindow : public QMainWindow {
  Q_OBJECT

 public:
  explicit CommonWindow(QWidget* parent = nullptr);
  void setWindowContent(QWidget* content);
  QWidget* titleBar() const;

 protected:
  void addTitleBarButton(QPushButton* button);
  bool event(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
#ifdef Q_OS_WIN
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#else
  bool nativeEvent(const QByteArray& eventType, void* message, long* result) override;
#endif
#endif

 private:
  enum ResizeEdge {
    NoEdge = 0,
    LeftEdge = 1,
    TopEdge = 2,
    RightEdge = 4,
    BottomEdge = 8,
  };

  int edgesAt(const QPoint& localPosition) const;
  void updateResizeCursor(int edges);
  void toggleMaximized();
  void updateTitleText();
  void updateTitleBarVisibility();
  void updateWindowMask();
#ifdef Q_OS_WIN
  void initializeNativeWindow();
#endif

  QWidget* shell_ = nullptr;
  QWidget* titleBar_ = nullptr;
  QLabel* titleLabel_ = nullptr;
  QPushButton* minimizeButton_ = nullptr;
  QPushButton* maximizeButton_ = nullptr;
  QPushButton* closeButton_ = nullptr;
  QVBoxLayout* shellLayout_ = nullptr;
  QWidget* content_ = nullptr;

  bool dragging_ = false;
  int resizingEdges_ = NoEdge;
  QPoint pressGlobalPosition_;
  QRect pressGeometry_;
};
