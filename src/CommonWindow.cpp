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

#include <algorithm>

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
#ifndef Q_OS_MACOS
  setWindowFlag(Qt::FramelessWindowHint, true);
  setAttribute(Qt::WA_TranslucentBackground, true);
#endif
  setAttribute(Qt::WA_StyledBackground, true);
  setMinimumSize(640, 560);

  shell_ = new QWidget(this);
  shell_->setObjectName("commonWindowShell");
#ifdef Q_OS_MACOS
  shell_->setStyleSheet("#commonWindowShell { background: #000000; border: none; }");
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
  shellLayout_->setContentsMargins(1, 1, 1, 1);
#endif
  shellLayout_->setSpacing(0);

  titleBar_ = new QWidget(shell_);
  titleBar_->setObjectName("commonTitleBar");
  titleBar_->setFixedHeight(42);
  titleBar_->setMouseTracking(true);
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

#ifndef Q_OS_MACOS
  qApp->installEventFilter(this);
#endif
  setMouseTracking(true);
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
  updateWindowMask();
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
