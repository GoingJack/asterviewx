#include "CommonWindow.h"

#include <QApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainterPath>
#include <QPushButton>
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

void presentWindow(QWidget* window) {
  // Clearing just Minimized preserves maximization across shortcut/tray opens.
  if (window->isMinimized()) window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
  window->show();
  window->raise();
  window->activateWindow();
}

Qt::WindowFlags dialogFlags(CommonDialog::Mode mode) {
  using Mode = CommonDialog::Mode;
  if (mode == Mode::QuickPopup)
    return Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;

  Qt::WindowFlags flags = mode == Mode::Window ? Qt::Window : Qt::Dialog;
  // Qt can drop FramelessWindowHint when CustomizeWindowHint requests a
  // native title and system controls. Only Cocoa uses that title bar.
#ifdef Q_OS_MACOS
  flags |= Qt::CustomizeWindowHint | Qt::WindowTitleHint;
#else
  flags |= Qt::FramelessWindowHint;
#endif
  flags |= Qt::WindowCloseButtonHint;
  if (mode != Mode::Fixed) flags |= Qt::WindowMaximizeButtonHint | Qt::WindowSystemMenuHint;
  if (mode == Mode::Window) flags |= Qt::WindowMinimizeButtonHint;
  return flags;
}

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
QPoint mouseGlobalPosition(QMouseEvent* event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  return event->globalPosition().toPoint();
#else
  return event->globalPos();
#endif
}
#endif
}  // namespace

#ifdef Q_OS_MACOS
void setMacWindowCloseOnly(WId windowId);
#endif

// Own the title bar and all platform-specific interactions in one place.
// A main window lays out its central widget, a dialog lays out its own surface.
class WindowFrame final : public QObject {
 public:
  WindowFrame(QWidget* window, QWidget* surface, bool fixed = false);
  QWidget* titleBar() const { return titleBar_; }
  QVBoxLayout* layout() const { return layout_; }
  bool addTitleBarButton(QPushButton* button);
#ifdef Q_OS_WIN
  bool nativeEvent(void* message, WindowEventResult* result);
#endif

 private:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void toggleMaximized();
  void updateTitleText();
  void updateWindowState();
  void updateWindowMask();
  Qt::Edges edgesAt(const QPoint& position) const;
#ifdef Q_OS_WIN
  HWND nativeHandle() const;
  void preserveRestoreBounds(bool hiding);
  void initializeNativeWindow();
  RECT restoreBounds_{};
#elif !defined(Q_OS_MACOS)
  void updateResizeCursor(Qt::Edges edges);
  Qt::Edges resizingEdges_;
  QPoint pressGlobalPosition_;
  QRect pressGeometry_;
#endif

  QWidget* window_;
  const bool fixed_;
  QVBoxLayout* layout_;
  QWidget* titleBar_;
  QLabel* titleLabel_;
  QHBoxLayout* actions_ = nullptr;
  QPushButton* maximizeButton_ = nullptr;
  bool dragging_ = false;
};

CommonWindow::CommonWindow(QWidget* parent) : QMainWindow(parent) {
  auto* shell = new QWidget(this);
  shell->setObjectName("commonWindowShell");
  setCentralWidget(shell);
  frame_ = new WindowFrame(this, shell);
}

void CommonWindow::setWindowContent(QWidget* content) {
  if (!content || content_ == content) return;
  if (content_) {
    frame_->layout()->removeWidget(content_);
    content_->setParent(nullptr);
  }
  content_ = content;
  frame_->layout()->addWidget(content_, 1);
}

QWidget* CommonWindow::titleBar() const { return frame_->titleBar(); }

void CommonWindow::showAndActivate() { presentWindow(this); }

void CommonWindow::addTitleBarButton(QPushButton* button) {
  frame_->addTitleBarButton(button);
}

CommonDialog::CommonDialog(Mode mode, QWidget* parent) : QDialog(parent, dialogFlags(mode)) {
  if (mode == Mode::QuickPopup) {
    // An anchored clipboard popup owns its transparent surface and focus rules.
    contentLayout_ = new QVBoxLayout(this);
    contentLayout_->setContentsMargins(0, 0, 0, 0);
    return;
  }
  frame_ = new WindowFrame(this, this, mode == Mode::Fixed);
  contentLayout_ = new QVBoxLayout;
  frame_->layout()->addLayout(contentLayout_, 1);
}

QWidget* CommonDialog::titleBar() const { return frame_ ? frame_->titleBar() : nullptr; }

void CommonDialog::showAndActivate() { presentWindow(this); }

bool CommonDialog::addTitleBarButton(QPushButton* button) {
  return frame_ && frame_->addTitleBarButton(button);
}

WindowFrame::WindowFrame(QWidget* window, QWidget* surface, bool fixed)
    : QObject(window), window_(window), fixed_(fixed) {
#ifndef Q_OS_MACOS
  window_->setWindowFlag(Qt::FramelessWindowHint);
#ifndef Q_OS_WIN
  window_->setAttribute(Qt::WA_TranslucentBackground);
  surface->setProperty("windowSquare", false);
#endif
#endif
  window_->setAttribute(Qt::WA_StyledBackground);
  layout_ = new QVBoxLayout(surface);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(0);
  if (fixed_) layout_->setSizeConstraint(QLayout::SetFixedSize);

  titleBar_ = new QWidget(surface);
  titleBar_->setObjectName("commonTitleBar");
  titleBar_->setFixedHeight(42);
  titleBar_->setMouseTracking(true);
  auto* titleLayout = new QHBoxLayout(titleBar_);
  titleLayout->setContentsMargins(14, 0, 0, 0);
  titleLayout->setSpacing(0);
  titleLabel_ = new QLabel(window_->windowTitle(), titleBar_);
  titleLabel_->setObjectName("commonTitleLabel");
  titleLabel_->setTextFormat(Qt::PlainText);
  titleLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  titleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  layout_->addWidget(titleBar_);

#ifdef Q_OS_MACOS
  // Cocoa provides native traffic lights, rounded corners and shadow.
  titleBar_->hide();
#else
  auto* logo = new QLabel(titleBar_);
  logo->setAttribute(Qt::WA_TransparentForMouseEvents);
  logo->setPixmap(QIcon(":/player-icons/app-mark.png").pixmap(22, 22));
  titleLayout->addWidget(logo);
  titleLayout->addSpacing(9);
  titleLayout->addWidget(titleLabel_, 1);
  titleLayout->addSpacing(10);
  actions_ = new QHBoxLayout;
  titleLayout->addLayout(actions_);

  const auto control = [&](const QString& name, const QString& icon, int size = 16) {
    auto* button = new QPushButton(titleBar_);
    button->setObjectName("windowButton");
    button->setProperty("windowControl", true);
    button->setAccessibleName(name);
    button->setIcon(QIcon(icon));
    button->setIconSize(QSize(size, size));
    // Dialog Return and tab order belong to the content, never to the frame.
    button->setAutoDefault(false);
    button->setFocusPolicy(Qt::NoFocus);
    titleLayout->addWidget(button);
    return button;
  };
  if (window_->windowFlags().testFlag(Qt::WindowMinimizeButtonHint)) {
    auto* minimize = control(CommonWindow::tr("Minimize"), ":/player-icons/minimize.svg");
    connect(minimize, &QPushButton::clicked, window_, &QWidget::showMinimized);
  }
  if (!fixed_) {
    maximizeButton_ = control(CommonWindow::tr("Maximize"), ":/player-icons/maximize.svg");
    connect(maximizeButton_, &QPushButton::clicked, this, &WindowFrame::toggleMaximized);
  }
  auto* close = control(CommonWindow::tr("Close"), ":/player-icons/close.svg", 22);
  close->setObjectName("closeWindowButton");
  connect(close, &QPushButton::clicked, window_, &QWidget::close);
#endif

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
  window_->installEventFilter(this);
  titleBar_->installEventFilter(this);
  titleLabel_->installEventFilter(this);
#else
  // Edges can fall inside any child of this window.
  window_->setMouseTracking(true);
  qApp->installEventFilter(this);
#endif
}

bool WindowFrame::addTitleBarButton(QPushButton* button) {
  if (!actions_) return false;
  button->setProperty("windowControl", true);
  button->setAutoDefault(false);
  actions_->addWidget(button);
  return true;
}

void WindowFrame::updateTitleText() {
  const auto title = window_->windowTitle();
  const auto caption = titleLabel_->fontMetrics().elidedText(title, Qt::ElideMiddle,
                                                            titleLabel_->width());
  titleLabel_->setText(caption);
  titleBar_->setToolTip(caption == title ? QString() : title);
}

void WindowFrame::toggleMaximized() {
  if (!maximizeButton_ || window_->isFullScreen()) return;
#ifdef Q_OS_WIN
  // Qt 6 can emulate frameless maximization with a plain resize. Windows
  // then saves that enlarged rectangle as the restore size on minimize.
  // Use native placement for both halves of the operation.
  if (const auto hwnd = nativeHandle()) {
    ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
    return;
  }
#endif
  window_->isMaximized() ? window_->showNormal() : window_->showMaximized();
}

void WindowFrame::updateWindowState() {
#ifndef Q_OS_MACOS
  titleBar_->setVisible(!window_->isFullScreen());
  if (maximizeButton_) {
    const bool zoomed = window_->isMaximized();
    maximizeButton_->setIcon(QIcon(zoomed ? ":/player-icons/restore.svg"
                                          : ":/player-icons/maximize.svg"));
    maximizeButton_->setAccessibleName(zoomed ? CommonWindow::tr("Restore")
                                              : CommonWindow::tr("Maximize"));
  }
  QTimer::singleShot(0, this, &WindowFrame::updateWindowMask);
#endif
}

bool WindowFrame::eventFilter(QObject* watched, QEvent* event) {
  if (watched == window_) {
    switch (event->type()) {
      case QEvent::WindowTitleChange: updateTitleText(); break;
      case QEvent::WindowStateChange: updateWindowState(); break;
#ifdef Q_OS_WIN
      case QEvent::Hide:
      case QEvent::ShowToParent:
        if (!fixed_ && !event->spontaneous()) preserveRestoreBounds(event->type() == QEvent::Hide);
        break;
      case QEvent::Show:
        // Qt can replace HWND styles while showing or re-showing a dialog.
        initializeNativeWindow();
        QTimer::singleShot(0, this, &WindowFrame::initializeNativeWindow);
        break;
#elif defined(Q_OS_MACOS)
      case QEvent::Show:
        if (fixed_ && QGuiApplication::platformName() == QStringLiteral("cocoa"))
          setMacWindowCloseOnly(window_->winId());
        break;
#else
      case QEvent::Resize: updateWindowMask(); break;
#endif
      default: break;
    }
  }
  if (watched == titleLabel_ &&
      (event->type() == QEvent::Resize || event->type() == QEvent::FontChange))
    updateTitleText();

#ifndef Q_OS_MACOS
  if (watched == titleBar_ && event->type() == QEvent::MouseButtonDblClick &&
      static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
    toggleMaximized();
    return true;
  }
#ifdef Q_OS_WIN
  if (watched != titleBar_) return false;
  if (event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton && !window_->isMaximized() && !window_->isFullScreen()) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
      // WM_NCCALCSIZE returns the top edge to Qt. Some versions deliver a
      // client press even after HTTOP, so prefer resize in that narrow band.
      const auto edges = edgesAt(titleBar_->mapTo(window_, mouse->pos()));
      if (edges && window_->windowHandle() && window_->windowHandle()->startSystemResize(edges))
        return true;
#endif
      dragging_ = true;
    }
  } else if (event->type() == QEvent::MouseMove && dragging_) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (!(mouse->buttons() & Qt::LeftButton)) return false;
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    if (window_->windowHandle() && window_->windowHandle()->startSystemMove()) {
      dragging_ = false;
      return true;
    }
#else
    if (const auto hwnd = nativeHandle()) {
      dragging_ = false;
      ReleaseCapture();
      SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, GetMessagePos());
      return true;
    }
#endif
  } else if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::Leave) {
    dragging_ = false;
  }
#else
  if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove &&
      event->type() != QEvent::MouseButtonRelease)
    return false;
  auto* widget = qobject_cast<QWidget*>(watched);
  if (!widget || widget->window() != window_) return false;
  if (event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton || window_->isMaximized() || window_->isFullScreen())
      return false;
    const QPoint global = mouseGlobalPosition(mouse);
    resizingEdges_ = edgesAt(window_->mapFromGlobal(global));
    dragging_ = !resizingEdges_ && widget == titleBar_;
    if (dragging_ || resizingEdges_) {
      pressGlobalPosition_ = global;
      pressGeometry_ = window_->geometry();
      return true;
    }
  } else if (event->type() == QEvent::MouseMove) {
    const QPoint global = mouseGlobalPosition(static_cast<QMouseEvent*>(event));
    const QPoint delta = global - pressGlobalPosition_;
    if (resizingEdges_) {
      QRect next = pressGeometry_;
      if (resizingEdges_ & Qt::LeftEdge)
        next.setLeft(std::min(next.left() + delta.x(), next.right() - window_->minimumWidth() + 1));
      if (resizingEdges_ & Qt::RightEdge)
        next.setWidth(std::max(window_->minimumWidth(), next.width() + delta.x()));
      if (resizingEdges_ & Qt::TopEdge)
        next.setTop(std::min(next.top() + delta.y(), next.bottom() - window_->minimumHeight() + 1));
      if (resizingEdges_ & Qt::BottomEdge)
        next.setHeight(std::max(window_->minimumHeight(), next.height() + delta.y()));
      window_->setGeometry(next);
      return true;
    }
    if (dragging_) {
      window_->move(pressGeometry_.topLeft() + delta);
      return true;
    }
    updateResizeCursor(edgesAt(window_->mapFromGlobal(global)));
  } else if (event->type() == QEvent::MouseButtonRelease && (dragging_ || resizingEdges_)) {
    dragging_ = false;
    resizingEdges_ = {};
    return true;
  }
#endif
#endif
  return false;
}

Qt::Edges WindowFrame::edgesAt(const QPoint& position) const {
  Qt::Edges edges;
  if (fixed_ || window_->isMaximized() || window_->isFullScreen()) return edges;
  if (position.x() <= kResizeBorder) edges |= Qt::LeftEdge;
  if (position.x() >= window_->width() - kResizeBorder) edges |= Qt::RightEdge;
  if (position.y() <= kResizeBorder) edges |= Qt::TopEdge;
  if (position.y() >= window_->height() - kResizeBorder) edges |= Qt::BottomEdge;
  return edges;
}

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
void WindowFrame::updateResizeCursor(Qt::Edges edges) {
  if (edges == (Qt::LeftEdge | Qt::TopEdge) || edges == (Qt::RightEdge | Qt::BottomEdge))
    window_->setCursor(Qt::SizeFDiagCursor);
  else if (edges == (Qt::RightEdge | Qt::TopEdge) || edges == (Qt::LeftEdge | Qt::BottomEdge))
    window_->setCursor(Qt::SizeBDiagCursor);
  else if (edges & (Qt::LeftEdge | Qt::RightEdge))
    window_->setCursor(Qt::SizeHorCursor);
  else if (edges & (Qt::TopEdge | Qt::BottomEdge))
    window_->setCursor(Qt::SizeVerCursor);
  else
    window_->unsetCursor();
}
#endif

void WindowFrame::updateWindowMask() {
#ifdef Q_OS_MACOS
  return;
#elif defined(Q_OS_WIN)
  if (const auto hwnd = nativeHandle()) {
    // DWMWA_WINDOW_CORNER_PREFERENCE is available on Windows 11. Passing the
    // numeric attribute keeps the binary compatible with older SDKs/Windows.
    const DWORD preference = (window_->isMaximized() || window_->isFullScreen()) ? 1u : 2u;
    DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(33),
                          &preference, sizeof(preference));
  }
  return;
#else
  const bool square = window_->isMaximized() || window_->isFullScreen();
  auto* surface = layout_->parentWidget();
  if (surface->property("windowSquare").toBool() != square) {
    surface->setProperty("windowSquare", square);
    surface->style()->unpolish(surface);
    surface->style()->polish(surface);
  }
  if (square) {
    window_->clearMask();
    return;
  }
  QPainterPath path;
  path.addRoundedRect(window_->rect(), kWindowRadius, kWindowRadius);
  window_->setMask(QRegion(path.toFillPolygon().toPolygon()));
#endif
}

#ifdef Q_OS_WIN
HWND WindowFrame::nativeHandle() const {
  // Offscreen and other platform plugins do not provide Windows handles.
  if (QGuiApplication::platformName() != QStringLiteral("windows")) return nullptr;
  return reinterpret_cast<HWND>(window_->internalWinId());
}

void WindowFrame::preserveRestoreBounds(bool hiding) {
  // Qt can replace the HWND or its restore rectangle when re-showing a
  // maximized window. Hide precedes the change and ShowToParent follows it.
  const auto hwnd = nativeHandle();
  WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
  if (hwnd && window_->isMaximized() && GetWindowPlacement(hwnd, &placement)) {
    if (hiding) {
      restoreBounds_ = placement.rcNormalPosition;
      return;
    }
    if (!IsRectEmpty(&restoreBounds_) && !EqualRect(&restoreBounds_, &placement.rcNormalPosition)) {
      placement.rcNormalPosition = restoreBounds_;
      SetWindowPlacement(hwnd, &placement);
    }
  }
  SetRectEmpty(&restoreBounds_);
}

void WindowFrame::initializeNativeWindow() {
  const auto hwnd = nativeHandle();
  if (!hwnd) return;

  LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
  style |= WS_CAPTION | WS_SYSMENU;
  style &= ~(WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
  if (!fixed_) style |= WS_THICKFRAME | WS_MAXIMIZEBOX;
  if (window_->windowFlags().testFlag(Qt::WindowMinimizeButtonHint)) style |= WS_MINIMIZEBOX;
  SetWindowLongPtr(hwnd, GWL_STYLE, style);

  // Preserve a sliver of the DWM frame for native shadow and smooth corners.
  const MARGINS margins{1, 1, 1, 1};
  DwmExtendFrameIntoClientArea(hwnd, &margins);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
               SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE |
                   SWP_NOZORDER | SWP_NOACTIVATE);
  updateWindowMask();
}

bool CommonWindow::nativeEvent(const QByteArray& type, void* message, WindowEventResult* result) {
  if (frame_ && frame_->nativeEvent(message, result)) return true;
  return QMainWindow::nativeEvent(type, message, result);
}

bool CommonDialog::nativeEvent(const QByteArray& type, void* message, WindowEventResult* result) {
  if (frame_ && frame_->nativeEvent(message, result)) return true;
  return QDialog::nativeEvent(type, message, result);
}

bool WindowFrame::nativeEvent(void* message, WindowEventResult* result) {
  auto* msg = static_cast<MSG*>(message);
  if (!msg || !result) return false;

  if (!fixed_ && msg->message == WM_GETMINMAXINFO) {
    auto* info = reinterpret_cast<MINMAXINFO*>(msg->lParam);
    if (info) {
      // Handling this message bypasses Qt's minimum-size calculation. Windows
      // tracks the outer frame in physical pixels, Qt constrains the client area.
      const auto scale = window_->devicePixelRatioF();
      LONG minWidth = qRound(window_->minimumWidth() * scale);
      LONG minHeight = qRound(window_->minimumHeight() * scale);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
      // Qt 5 retains the two side borders and bottom border when restored.
      // Never count the extra top inset of a maximized HWND as a minimum.
      RECT outer{}, client{};
      POINT origin{};
      if (!IsIconic(msg->hwnd) && GetWindowRect(msg->hwnd, &outer) &&
          GetClientRect(msg->hwnd, &client) && ClientToScreen(msg->hwnd, &origin)) {
        minWidth += std::max(0L, outer.right - outer.left - client.right);
        minHeight += std::max(0L, outer.bottom - origin.y - client.bottom);
      }
#endif
      info->ptMinTrackSize.x = std::max(info->ptMinTrackSize.x, minWidth);
      info->ptMinTrackSize.y = std::max(info->ptMinTrackSize.y, minHeight);
      // Keep the native maximum, which includes invisible resize borders.
      // WM_NCCALCSIZE below constrains only the visible client area.
      *result = 0;
      return true;
    }
  }

  if (msg->message == WM_NCCALCSIZE) {
    *result = 0;
    // A maximized HWND extends its invisible resize border past the monitor.
    // Keep the entire title bar and the last content row in the work area.
    if (msg->wParam && IsZoomed(msg->hwnd) && !window_->isFullScreen()) {
      auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
      if (params) {
        auto& bounds = params->rgrc[0];
        const auto monitor = MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof(MONITORINFO)};
        RECT visible{};
        if (GetMonitorInfo(monitor, &info) && IntersectRect(&visible, &bounds, &info.rcWork)) {
          bounds = visible;
          return true;
        }
      }
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Qt 6 treats a frameless window's outer rect as its client rect. Leaving
    // a second frame here clips the right/bottom edges and makes even a valid
    // resize to minimumSize() disagree with Windows. WM_NCHITTEST below still
    // provides all eight native resize handles.
    return true;
#else
    if (fixed_ || !msg->wParam) return true;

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

  if (!fixed_ && msg->message == WM_NCHITTEST && !window_->isMaximized() && !window_->isFullScreen()) {
    POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
    if (!ScreenToClient(msg->hwnd, &point)) return false;
    RECT clientRect{};
    if (!GetClientRect(msg->hwnd, &clientRect)) return false;

    const qreal scale = std::max<qreal>(1.0, window_->devicePixelRatioF());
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
      const QPoint titleOrigin = titleBar_->mapTo(window_, QPoint(0, 0));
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

  return false;
}
#endif
