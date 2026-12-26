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
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
  shell_->setStyleSheet("#commonWindowShell { background: #000000; border: none; }");
#else
  shell_->setStyleSheet(
      "#commonWindowShell { background: #000000; border: 1px solid #303542;"
      " border-radius: 12px; }"
      "#commonWindowShell[windowSquare=\"true\"] { border-radius: 0; }");
#endif
  QMainWindow::setCentralWidget(shell_);

  shellLayout_ = new QVBoxLayout(shell_);
  shellLayout_->setContentsMargins(0, 0, 0, 0);
  shellLayout_->setSpacing(0);

  titleBar_ = new QWidget(shell_);
  titleBar_->setObjectName("commonTitleBar");
  titleBar_->setFixedHeight(42);
  titleBar_->setMouseTracking(true);
#ifdef Q_OS_WIN
  titleBar_->installEventFilter(this);
#endif
  auto* titleLayout = new QHBoxLayout(titleBar_);
  titleLayout->setContentsMargins(14, 0, 0, 0);
  titleLayout->setSpacing(0);

  titleLabel_ = new QLabel(windowTitle(), titleBar_);
  titleLabel_->setObjectName("commonTitleLabel");
  titleLabel_->setTextFormat(Qt::PlainText);
  titleLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  titleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
#ifdef Q_OS_WIN
  titleLabel_->installEventFilter(this);
#endif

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
  minimizeButton_->setAccessibleName(tr("Minimize"));
  maximizeButton_->setAccessibleName(tr("Maximize"));
  closeButton_->setAccessibleName(tr("Close"));
  minimizeButton_->setIcon(QIcon(":/player-icons/minimize.svg"));
  maximizeButton_->setIcon(QIcon(":/player-icons/maximize.svg"));
  closeButton_->setIcon(QIcon(":/player-icons/close.svg"));
  minimizeButton_->setIconSize(QSize(16, 16));
  maximizeButton_->setIconSize(QSize(16, 16));
  closeButton_->setIconSize(QSize(22, 22));
  auto* logo = new QLabel(titleBar_);
  logo->setAttribute(Qt::WA_TransparentForMouseEvents);
  logo->setPixmap(QIcon(":/player-icons/app-mark.png").pixmap(22, 22));
  titleLayout->addWidget(logo);
  titleLayout->addSpacing(9);
  titleLayout->addWidget(titleLabel_, 1);
  titleLayout->addSpacing(10);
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
  // Reapply the native resize frame after Qt finishes updating the initial
  // top-level HWND styles.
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

void CommonWindow::addTitleBarButton(QPushButton* button) {
  auto* layout = static_cast<QHBoxLayout*>(titleBar_->layout());
  button->setProperty("windowControl", true);
  layout->insertWidget(layout->indexOf(minimizeButton_), button);
}

bool CommonWindow::event(QEvent* event) {
  if (event->type() == QEvent::WindowTitleChange && titleLabel_) {
    updateTitleText();
  } else if (event->type() == QEvent::WindowStateChange) {
    if (titleBar_) updateTitleBarVisibility();
    QTimer::singleShot(0, this, &CommonWindow::updateWindowMask);
#ifndef Q_OS_MACOS
    maximizeButton_->setIcon(QIcon(isMaximized() ? ":/player-icons/restore.svg"
                                                : ":/player-icons/maximize.svg"));
    maximizeButton_->setAccessibleName(isMaximized() ? tr("Restore") : tr("Maximize"));
#endif
  }
  return QMainWindow::event(event);
}

void CommonWindow::updateTitleText() {
  const QString caption = titleLabel_->fontMetrics().elidedText(
      windowTitle(), Qt::ElideMiddle, titleLabel_->width());
  titleLabel_->setText(caption);
  titleBar_->setToolTip(caption == windowTitle() ? QString() : windowTitle());
}

bool CommonWindow::eventFilter(QObject* watched, QEvent* event) {
  if (watched == titleLabel_ && (event->type() == QEvent::Resize ||
                                 event->type() == QEvent::FontChange))
    updateTitleText();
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
      if (resizingEdges_ & LeftEdge)
        next.setLeft(std::min(next.left() + delta.x(), next.right() - minimumWidth() + 1));
      if (resizingEdges_ & RightEdge)
        next.setWidth(std::max(minimumWidth(), next.width() + delta.x()));
      if (resizingEdges_ & TopEdge)
        next.setTop(std::min(next.top() + delta.y(), next.bottom() - minimumHeight() + 1));
      if (resizingEdges_ & BottomEdge)
        next.setHeight(std::max(minimumHeight(), next.height() + delta.y()));
      setGeometry(next);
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

  // Preserve a sliver of the DWM frame for native shadow and smooth corners.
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
      // Handling this message bypasses Qt's minimum-size calculation. Windows
      // tracks the outer frame in physical pixels, Qt constrains the client area.
      const auto scale = devicePixelRatioF();
      LONG minWidth = qRound(minimumWidth() * scale);
      LONG minHeight = qRound(minimumHeight() * scale);
      RECT outer{}, client{};
      if (!IsIconic(msg->hwnd) && GetWindowRect(msg->hwnd, &outer) &&
          GetClientRect(msg->hwnd, &client)) {
        minWidth += std::max(0L, outer.right - outer.left - client.right);
        minHeight += std::max(0L, outer.bottom - outer.top - client.bottom);
      }
      info->ptMinTrackSize.x = std::max(info->ptMinTrackSize.x, minWidth);
      info->ptMinTrackSize.y = std::max(info->ptMinTrackSize.y, minHeight);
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
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Qt 6 treats a frameless window's outer rect as its client rect. Leaving
    // a second frame here clips the right/bottom edges and makes even a valid
    // resize to minimumSize() disagree with Windows. WM_NCHITTEST below still
    // provides all eight native resize handles.
    return true;
#else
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
#endif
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
                                GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER));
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
