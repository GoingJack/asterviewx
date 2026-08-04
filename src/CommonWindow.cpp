#include "CommonWindow.h"

#include <QApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dwmapi.h>
#include <windows.h>
#include <windowsx.h>
#endif

namespace {

constexpr int kResizeBorder = 6;
constexpr int kWindowRadius = 12;

QPoint mouseGlobalPosition(QMouseEvent* event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  return event->globalPosition().toPoint();
#else
  return event->globalPos();
#endif
}

}  // namespace

CommonWindow::CommonWindow(QWidget* parent) : QMainWindow(parent) {
#ifdef Q_OS_WIN
  setWindowFlag(Qt::FramelessWindowHint, true);
  setAttribute(Qt::WA_NativeWindow, true);
#elif !defined(Q_OS_MACOS)
  setWindowFlag(Qt::FramelessWindowHint, true);
  setAttribute(Qt::WA_TranslucentBackground, true);
#endif
  setAttribute(Qt::WA_StyledBackground, true);
  setMinimumSize(640, 560);

  shell_ = new QWidget(this);
  shell_->setObjectName("commonWindowShell");
#ifdef Q_OS_MACOS
  shell_->setStyleSheet("#commonWindowShell { background: #000000; border: none; }");
#elif defined(Q_OS_WIN)
  shell_->setStyleSheet(
      "#commonWindowShell { background: #000000; border: none; }"
      "#commonTitleBar { background: #f6f6f7; border: none; }"
      "#commonTitleLabel { color: #45464d; font-size: 13px; font-weight: 600;"
      " background: transparent; }"
      "QPushButton[windowControl=\"true\"] { border: none; background: transparent;"
      " color: #55565d; min-width: 34px; max-width: 34px;"
      " min-height: 30px; max-height: 30px; font-size: 15px; }"
      "QPushButton[windowControl=\"true\"]:hover { background: rgba(0, 0, 0, 18); }"
      "QPushButton#closeWindowButton:hover { background: #e95454; color: white; }");
#else
  shell_->setStyleSheet(
      "#commonWindowShell { background: #000000; border: 1px solid #24252a;"
      " border-radius: 12px; }"
      "#commonWindowShell[windowSquare=\"true\"] { border-radius: 0; }"
      "#commonTitleBar { background: #f6f6f7; border: none; }"
      "#commonTitleLabel { color: #45464d; font-size: 13px; font-weight: 600;"
      " background: transparent; }"
      "QPushButton[windowControl=\"true\"] { border: none; background: transparent;"
      " color: #55565d; min-width: 34px; max-width: 34px;"
      " min-height: 30px; max-height: 30px; font-size: 15px; }"
      "QPushButton[windowControl=\"true\"]:hover { background: rgba(0, 0, 0, 18); }"
      "QPushButton#closeWindowButton:hover { background: #e95454; color: white; }");
#endif
  QMainWindow::setCentralWidget(shell_);

  shellLayout_ = new QVBoxLayout(shell_);
#ifdef Q_OS_MACOS
  shellLayout_->setContentsMargins(0, 0, 0, 0);
#else
  shellLayout_->setContentsMargins(0, 0, 0, 0);
#endif
  shellLayout_->setSpacing(0);

  titleBar_ = new QWidget(shell_);
  titleBar_->setObjectName("commonTitleBar");
  titleBar_->setFixedHeight(42);
  titleBar_->setMouseTracking(true);
#ifdef Q_OS_WIN
  titleBar_->installEventFilter(this);
#endif
  auto* titleLayout = new QHBoxLayout(titleBar_);
  titleLayout->setContentsMargins(14, 3, 8, 3);
  titleLayout->setSpacing(7);

  titleLabel_ = new QLabel(windowTitle(), titleBar_);
  titleLabel_->setObjectName("commonTitleLabel");
  titleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);

#ifdef Q_OS_MACOS
  // macOS owns the title bar, traffic lights, rounded corners and shadow.
  // Keeping the native frame also preserves standard hover glyphs and spacing.
  titleBar_->hide();
#else
  minimizeButton_ = new QPushButton(titleBar_);
  maximizeButton_ = new QPushButton(titleBar_);
  closeButton_ = new QPushButton(titleBar_);
  minimizeButton_->setObjectName("windowButton");
  maximizeButton_->setObjectName("windowButton");
  closeButton_->setObjectName("closeWindowButton");
  minimizeButton_->setProperty("windowControl", true);
  maximizeButton_->setProperty("windowControl", true);
  closeButton_->setProperty("windowControl", true);
  minimizeButton_->setText(QString::fromUtf8("−"));
  maximizeButton_->setText(QString::fromUtf8("□"));
  closeButton_->setText(QString::fromUtf8("×"));
  titleLayout->addWidget(titleLabel_, 1);
  titleLayout->addWidget(minimizeButton_);
  titleLayout->addWidget(maximizeButton_);
  titleLayout->addWidget(closeButton_);
#endif
  shellLayout_->addWidget(titleBar_);

#ifndef Q_OS_MACOS
  connect(minimizeButton_, &QPushButton::clicked, this, &QWidget::showMinimized);
  connect(maximizeButton_, &QPushButton::clicked, this, &CommonWindow::toggleMaximized);
  connect(closeButton_, &QPushButton::clicked, this, &QWidget::close);
#endif

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
  qApp->installEventFilter(this);
#endif
  setMouseTracking(true);
#ifdef Q_OS_WIN
  initializeNativeWindow();
  // Qt may update HWND styles while the top-level window is first shown.
  // Reapply the native resize frame afterwards, matching stellar-desktop's
  // deferred initWindowStyle() behavior.
  QTimer::singleShot(0, this, &CommonWindow::initializeNativeWindow);
#endif
}

void CommonWindow::setWindowContent(QWidget* content) {
  if (!content || content_ == content) return;
  if (content_) {
    shellLayout_->removeWidget(content_);
    content_->setParent(nullptr);
  }
  content_ = content;
  content_->setParent(shell_);
  shellLayout_->addWidget(content_, 1);
}

QWidget* CommonWindow::titleBar() const { return titleBar_; }

bool CommonWindow::event(QEvent* event) {
  if (event->type() == QEvent::WindowTitleChange && titleLabel_) {
    titleLabel_->setText(windowTitle());
  } else if (event->type() == QEvent::WindowStateChange) {
    if (titleBar_) updateTitleBarVisibility();
    QTimer::singleShot(0, this, &CommonWindow::updateWindowMask);
#ifndef Q_OS_MACOS
    maximizeButton_->setText(isMaximized() ? QString::fromUtf8("❐")
                                            : QString::fromUtf8("□"));
#endif
  }
  return QMainWindow::event(event);
}

bool CommonWindow::eventFilter(QObject* watched, QEvent* event) {
#ifdef Q_OS_MACOS
  return QMainWindow::eventFilter(watched, event);
#elif defined(Q_OS_WIN)
  // Windows resize is handled entirely by WM_NCHITTEST below. Keep this
  // filter local to the title bar so ordinary application mouse events never
  // enter the window-management hot path.
  if (watched == titleBar_) {
    if (event->type() == QEvent::MouseButtonDblClick) {
      toggleMaximized();
      return true;
    }
    if (event->type() == QEvent::MouseButtonPress) {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() == Qt::LeftButton && !isMaximized() &&
          !isFullScreen()) {
        // The top frame is intentionally returned to the Qt client area by
        // WM_NCCALCSIZE. Some Qt/Windows combinations consequently deliver a
        // client mouse press even after WM_NCHITTEST reported HTTOP. Prefer a
        // native resize before arming title-bar movement in that narrow band.
        const int resizeEdges = edgesAt(titleBar_->mapTo(this, mouse->pos()));
        if (resizeEdges != NoEdge && windowHandle()) {
          Qt::Edges edges;
          if (resizeEdges & LeftEdge) edges |= Qt::LeftEdge;
          if (resizeEdges & TopEdge) edges |= Qt::TopEdge;
          if (resizeEdges & RightEdge) edges |= Qt::RightEdge;
          if (resizeEdges & BottomEdge) edges |= Qt::BottomEdge;
          if (windowHandle()->startSystemResize(edges)) return true;
        }
        dragging_ = true;
      }
    } else if (event->type() == QEvent::MouseMove && dragging_) {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if ((mouse->buttons() & Qt::LeftButton) && windowHandle() &&
          windowHandle()->startSystemMove()) {
        event->accept();
        return true;
      }
    } else if (event->type() == QEvent::MouseButtonRelease ||
               event->type() == QEvent::Leave) {
      dragging_ = false;
    }
  }
  return QMainWindow::eventFilter(watched, event);
#else
  auto* widget = qobject_cast<QWidget*>(watched);
  if (!widget || widget->window() != this) return QMainWindow::eventFilter(watched, event);

  if (event->type() == QEvent::MouseButtonDblClick &&
      (widget == titleBar_ || widget == titleLabel_)) {
      toggleMaximized();
    return true;
  }

  if (event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton) return false;
    const QPoint global = mouseGlobalPosition(mouse);
    const int edges = edgesAt(mapFromGlobal(global));
    if (edges != NoEdge && !isMaximized() && !isFullScreen()) {
      resizingEdges_ = edges;
      pressGlobalPosition_ = global;
      pressGeometry_ = geometry();
      return true;
    }
    if (widget == titleBar_ || widget == titleLabel_) {
      dragging_ = true;
      pressGlobalPosition_ = global;
      pressGeometry_ = geometry();
      return true;
    }
  } else if (event->type() == QEvent::MouseMove) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    const QPoint global = mouseGlobalPosition(mouse);
    if (resizingEdges_ != NoEdge) {
      QRect next = pressGeometry_;
      const QPoint delta = global - pressGlobalPosition_;
      if (resizingEdges_ & LeftEdge) next.setLeft(next.left() + delta.x());
      if (resizingEdges_ & RightEdge) next.setRight(next.right() + delta.x());
      if (resizingEdges_ & TopEdge) next.setTop(next.top() + delta.y());
      if (resizingEdges_ & BottomEdge) next.setBottom(next.bottom() + delta.y());
      if (next.width() >= minimumWidth() && next.height() >= minimumHeight()) setGeometry(next);
      return true;
    }
    if (dragging_) {
      move(pressGeometry_.topLeft() + global - pressGlobalPosition_);
      return true;
    }
    updateResizeCursor(edgesAt(mapFromGlobal(global)));
  } else if (event->type() == QEvent::MouseButtonRelease) {
    if (dragging_ || resizingEdges_ != NoEdge) {
      dragging_ = false;
      resizingEdges_ = NoEdge;
      return true;
    }
  }
  return QMainWindow::eventFilter(watched, event);
#endif
}

void CommonWindow::resizeEvent(QResizeEvent* event) {
  QMainWindow::resizeEvent(event);
#ifndef Q_OS_WIN
  updateWindowMask();
#endif
}

int CommonWindow::edgesAt(const QPoint& position) const {
  if (isMaximized() || isFullScreen()) return NoEdge;
  int edges = NoEdge;
  if (position.x() <= kResizeBorder) edges |= LeftEdge;
  if (position.x() >= width() - kResizeBorder) edges |= RightEdge;
  if (position.y() <= kResizeBorder) edges |= TopEdge;
  if (position.y() >= height() - kResizeBorder) edges |= BottomEdge;
  return edges;
}

void CommonWindow::updateResizeCursor(int edges) {
  if (edges == (LeftEdge | TopEdge) || edges == (RightEdge | BottomEdge)) {
    setCursor(Qt::SizeFDiagCursor);
  } else if (edges == (RightEdge | TopEdge) || edges == (LeftEdge | BottomEdge)) {
    setCursor(Qt::SizeBDiagCursor);
  } else if (edges & (LeftEdge | RightEdge)) {
    setCursor(Qt::SizeHorCursor);
  } else if (edges & (TopEdge | BottomEdge)) {
    setCursor(Qt::SizeVerCursor);
  } else if (!dragging_ && resizingEdges_ == NoEdge) {
    unsetCursor();
  }
}

void CommonWindow::toggleMaximized() {
  isMaximized() ? showNormal() : showMaximized();
}

void CommonWindow::updateTitleBarVisibility() {
#ifdef Q_OS_MACOS
  titleBar_->hide();
#else
  titleBar_->setVisible(!isFullScreen());
#endif
}

void CommonWindow::updateWindowMask() {
#ifdef Q_OS_MACOS
  clearMask();
  return;
#elif defined(Q_OS_WIN)
  const HWND hwnd = reinterpret_cast<HWND>(winId());
  if (hwnd) {
    // DWMWA_WINDOW_CORNER_PREFERENCE is available on Windows 11. Passing the
    // numeric attribute keeps the binary compatible with older SDKs/Windows.
    const DWORD preference = (isMaximized() || isFullScreen()) ? 1u : 2u;
    DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(33),
                          &preference, sizeof(preference));
  }
  return;
#else
  const bool square = isMaximized() || isFullScreen();
  shell_->setProperty("windowSquare", square);
  shell_->style()->unpolish(shell_);
  shell_->style()->polish(shell_);
  if (square) {
    clearMask();
    return;
  }
  QPainterPath path;
  path.addRoundedRect(rect(), kWindowRadius, kWindowRadius);
  setMask(QRegion(path.toFillPolygon().toPolygon()));
#endif
}

#ifdef Q_OS_WIN
void CommonWindow::initializeNativeWindow() {
  const HWND hwnd = reinterpret_cast<HWND>(winId());
  if (!hwnd) return;

  LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
  style |= WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
           WS_MAXIMIZEBOX | WS_SYSMENU;
  SetWindowLongPtr(hwnd, GWL_STYLE, style);

  // This is the business-free core of stellar-desktop's Windows window:
  // preserve a sliver of the DWM frame for native shadow and smooth corners.
  const MARGINS margins{1, 1, 1, 1};
  DwmExtendFrameIntoClientArea(hwnd, &margins);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
               SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE |
                   SWP_NOZORDER | SWP_NOACTIVATE);
  updateWindowMask();
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
bool CommonWindow::nativeEvent(const QByteArray& eventType, void* message,
                               qintptr* result) {
#else
bool CommonWindow::nativeEvent(const QByteArray& eventType, void* message,
                               long* result) {
#endif
  Q_UNUSED(eventType);
  auto* msg = static_cast<MSG*>(message);
  if (!msg || !result) return false;

  if (msg->message == WM_GETMINMAXINFO) {
    auto* info = reinterpret_cast<MINMAXINFO*>(msg->lParam);
    const HMONITOR monitor = MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{sizeof(MONITORINFO)};
    if (info && monitor && GetMonitorInfo(monitor, &monitorInfo)) {
      const RECT& work = monitorInfo.rcWork;
      const RECT& screen = monitorInfo.rcMonitor;
      info->ptMaxPosition.x = work.left - screen.left;
      info->ptMaxPosition.y = work.top - screen.top;
      info->ptMaxSize.x = work.right - work.left;
      info->ptMaxSize.y = work.bottom - work.top;
      *result = 0;
      return true;
    }
  }

  if (msg->message == WM_NCCALCSIZE) {
    *result = 0;
    if (!msg->wParam) return true;

    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
    if (!params) return true;

    // Preserve Windows' native left/right/bottom resize frame. Returning zero
    // for the whole message removes that frame and leaves only a narrow client
    // hit area, which makes a frameless window appear impossible to resize.
    // Restore only the top so the custom title bar still occupies that space.
    const LONG originalTop = params->rgrc[0].top;
    const LRESULT defaultResult =
        DefWindowProc(msg->hwnd, WM_NCCALCSIZE, msg->wParam, msg->lParam);
    if (defaultResult != 0) {
      *result = defaultResult;
      return true;
    }
    params->rgrc[0].top = originalTop;
    *result = 0;
    return true;
  }

  if (msg->message == WM_NCHITTEST && !isMaximized() && !isFullScreen()) {
    POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
    if (!ScreenToClient(msg->hwnd, &point)) return false;
    RECT clientRect{};
    if (!GetClientRect(msg->hwnd, &clientRect)) return false;

    const qreal scale = std::max<qreal>(1.0, devicePixelRatioF());
    // WM_NCHITTEST and GetClientRect both use native pixels. A slightly wider
    // hit area than the visible DWM border makes every edge easy to acquire
    // without involving Qt mouse tracking.
    const int border = std::max(qRound(kResizeBorder * scale),
                                GetSystemMetrics(SM_CXSIZEFRAME));
    const bool left = point.x >= clientRect.left && point.x < border;
    const bool right = point.x < clientRect.right &&
                       point.x >= clientRect.right - border;
    const bool top = point.y >= clientRect.top && point.y < border;
    const bool bottom = point.y < clientRect.bottom &&
                        point.y >= clientRect.bottom - border;
    if (top && left) *result = HTTOPLEFT;
    else if (top && right) *result = HTTOPRIGHT;
    else if (bottom && left) *result = HTBOTTOMLEFT;
    else if (bottom && right) *result = HTBOTTOMRIGHT;
    else if (left) *result = HTLEFT;
    else if (right) *result = HTRIGHT;
    else if (top) *result = HTTOP;
    else if (bottom) *result = HTBOTTOM;
    else if (titleBar_) {
      const QPoint titleOrigin = titleBar_->mapTo(this, QPoint(0, 0));
      const QRect titleRect(qRound(titleOrigin.x() * scale),
                            qRound(titleOrigin.y() * scale),
                            qRound(titleBar_->width() * scale),
                            qRound(titleBar_->height() * scale));
      if (!titleRect.contains(point.x, point.y)) return false;

      // Keep the custom title bar in the Qt client area. Its event filter
      // starts the native Windows move loop through QWindow::startSystemMove.
      *result = HTCLIENT;
    } else {
      return false;
    }
    return true;
  }

  return QMainWindow::nativeEvent(eventType, message, result);
}
#endif
