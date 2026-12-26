#include "ScreenSelectionOverlay.h"

#include "GlobalShortcut.h"
#include "ScreenCaptureSource.h"

#include <QGuiApplication>
#include <QMessageBox>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QButtonGroup>
#include <QInputDialog>
#include <QLineEdit>
#include <QKeySequence>
#include <QShortcut>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QFontMetrics>

#ifdef Q_OS_MACOS
void setScreenRecordingOverlayClickThrough(WId windowId, bool enabled);
#endif

ScreenSelectionOverlay::ScreenSelectionOverlay(QWidget* parent) : QWidget(parent) {
#if defined(ASTER_X11) || defined(Q_OS_WIN)
  pauseShortcut_ = new GlobalShortcut(this);
  stopShortcut_ = new GlobalShortcut(this);
  connect(pauseShortcut_, &GlobalShortcut::triggered, this, [this] {
    if (recording_) emit pauseRequested(!paused_);
  });
  connect(stopShortcut_, &GlobalShortcut::triggered, this, [this] {
    if (starting_ || recording_) emit stopRequested();
  });
#endif
  setWindowFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint);
  setAttribute(Qt::WA_DeleteOnClose, false);
  setAttribute(Qt::WA_TranslucentBackground);
  // Hover move events are required for resize cursors before a mouse button
  // is pressed. QWidget defaults to disabled mouse tracking.
  setMouseTracking(true);
  setCursor(Qt::CrossCursor);

  sizeLabel_ = new QLabel(this);
  sizeLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
  // Use a compact dimension badge rather than treating it
  // as a primary control.
  sizeLabel_->setStyleSheet(
      "background: white; color: #303643; border-radius: 7px; padding: 3px 7px; font-size: 12px; "
      "font-weight: 600;");
  sizeLabel_->hide();
  // Keep the toolbar in an independent auxiliary window.
  // This lets the full-screen mask be click-through while the toolbar stays
  // clickable during recording.
  toolbarWindow_ =
      new QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  toolbarWindow_->setAttribute(Qt::WA_TranslucentBackground);
  toolbarWindow_->setAttribute(Qt::WA_ShowWithoutActivating);
  toolbar_ = new QWidget(toolbarWindow_);
  // The toolbar is 40px high: 24px controls plus 8px vertical
  // padding. Keep that baseline so it remains visually secondary to the
  // selection frame.
  toolbar_->setStyleSheet("background: white; border-radius: 9px; color: #5f6676;");
  auto* layout = new QHBoxLayout(toolbar_);
  layout->setContentsMargins(12, 8, 12, 8);
  layout->setSpacing(8);
  cancelButton_ = new QPushButton(toolbar_);
  // Use an icon rather than a font glyph: the latter follows font baseline
  // metrics and made the × appear low/off-center inside its hover background.
  // Keep its stroke and color aligned with the screenshot copy action.
  cancelButton_->setIcon(QIcon(":/player-icons/screenshot-close.svg"));
  cancelButton_->setIconSize(QSize(18, 18));
  cancelButton_->setStyleSheet(
      "QPushButton { border: none; border-radius: 6px; } QPushButton:hover { background: #eef1f7; } "
      "QPushButton:pressed { background: #e0e5ee; }");
  cancelButton_->setFixedSize(24, 24);
  cancelButton_->setCursor(Qt::PointingHandCursor);
  durationLabel_ = new QLabel("00:00 / 30:00", toolbar_);
  durationLabel_->setStyleSheet("font-size: 12px; color: #6a7081;");
  actionButton_ = new QPushButton(toolbar_);
  actionButton_->setFixedHeight(24);
  actionButton_->setCursor(Qt::PointingHandCursor);
  actionButton_->setStyleSheet(
      "QPushButton { background: #5b73ff; color: white; border: none; border-radius: 6px; padding: "
      "0 9px; font-size: 12px; font-weight: 600; } QPushButton:hover { background: #4862f4; } "
      "QPushButton:pressed { background: #3f56da; } QPushButton:disabled { background: #b8c1f5; }");
  pauseButton_ = new QPushButton(tr("暂停"), toolbar_);
  pauseButton_->setObjectName("pauseRecording");
  pauseButton_->setCursor(Qt::PointingHandCursor);
  pauseButton_->setStyleSheet(
      "QPushButton { border: none; padding: 4px; } QPushButton:hover { color: #455bee; }");
  connect(pauseButton_, &QPushButton::clicked, this, [this] { emit pauseRequested(!paused_); });
  tools_ = new QWidget(toolbar_);
  tools_->setStyleSheet(
      "QPushButton { border: none; color: #303643; padding: 4px 7px; border-radius: 4px; }"
      "QPushButton:checked { color: #425ccc; background: #e7ebff; }"
      "QPushButton:hover { background: #f0f2fb; } QPushButton:disabled { color: #bbc0cc; }");
  auto* toolsLayout = new QHBoxLayout(tools_);
  toolsLayout->setContentsMargins(0, 0, 0, 0);
  toolsLayout->setSpacing(2);
  auto* group = new QButtonGroup(tools_);
  const auto tool = [&](const QString& label, ScreenshotEditor::Tool type) {
    auto* button = new QPushButton(label, tools_);
    button->setCursor(Qt::PointingHandCursor);
    button->setCheckable(true);
    button->setChecked(type == ScreenshotEditor::Select);
    group->addButton(button);
    toolsLayout->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, type] {
      stroke_.tool = type;
      drawing_ = false;
      activateWindow();
      setFocus();
    });
  };
  tool(tr("选区"), ScreenshotEditor::Select);
  tool(tr("箭头"), ScreenshotEditor::Arrow);
  tool(tr("文字"), ScreenshotEditor::Text);
  tool(tr("马赛克"), ScreenshotEditor::Mosaic);
  undoButton_ = new QPushButton(tr("撤销"), tools_);
  undoButton_->setToolTip(tr("撤销 (Ctrl+Z)"));
  undoButton_->setEnabled(false);
  toolsLayout->addWidget(undoButton_);
  connect(undoButton_, &QPushButton::clicked, this, &ScreenSelectionOverlay::undo);
  layout->addWidget(cancelButton_);
  layout->addWidget(durationLabel_);
  layout->addWidget(pauseButton_);
  layout->addWidget(tools_);
  layout->addWidget(actionButton_);
  actionButton_->setObjectName("captureAction");
  toolbarWindow_->hide();
  connect(cancelButton_, &QPushButton::clicked, this, &ScreenSelectionOverlay::cancel);
  connect(actionButton_, &QPushButton::clicked, this, [this] {
    if (mode_ == Mode::Screenshot) {
      finishScreenshot();
    } else if (recording_) {
      emit stopRequested();
    } else {
      startCountdown();
    }
  });

  countdownTimer_ = new QTimer(this);
  countdownTimer_->setInterval(1000);
  connect(countdownTimer_, &QTimer::timeout, this, [this] {
    --countdownValue_;
    if (countdownValue_ == 0) completeCountdown();
    update();
  });
  durationTimer_ = new QTimer(this);
  durationTimer_->setInterval(250);
  connect(durationTimer_, &QTimer::timeout, this, [this] {
    const qint64 secs = (elapsedMs_ + (paused_ ? 0 : duration_.elapsed())) / 1000;
    const int maximumSeconds = options_.limitSeconds();
    durationLabel_->setText(QString("%1:%2 / %3:%4")
                                .arg(secs / 60, 2, 10, QLatin1Char('0'))
                                .arg(secs % 60, 2, 10, QLatin1Char('0'))
                                .arg(maximumSeconds / 60, 2, 10, QLatin1Char('0'))
                                .arg(maximumSeconds % 60, 2, 10, QLatin1Char('0')));
    if (secs >= maximumSeconds && !limitReached_) {
      limitReached_ = true;
      durationTimer_->stop();
      emit stopRequested();
    }
  });
}

ScreenSelectionOverlay::~ScreenSelectionOverlay() {
  delete toolbarWindow_;
}

void ScreenSelectionOverlay::begin(const ScreenRecordOptions& options) {
  mode_ = Mode::Recording;
  options_ = options;
  recording_ = false;
  starting_ = false;
  countdownValue_ = 0;
  limitReached_ = false;
  countdownTimer_->stop();
  durationTimer_->stop();
  durationLabel_->setText(options.format == ScreenRecordOptions::Format::Gif ? "00:00 / 03:00"
                                                                             : "00:00 / 30:00");
  setAttribute(Qt::WA_TransparentForMouseEvents, false);
#ifdef Q_OS_MACOS
  setScreenRecordingOverlayClickThrough(winId(), false);
#endif
  QScreen* target = QGuiApplication::screenAt(QCursor::pos());
  if (!target) target = QGuiApplication::primaryScreen();
  if (!target) {
    cancel();
    return;
  }
  targetScreen_ = target;
  setGeometry(target->geometry());
  selection_ = options.fullScreen ? rect() : QRect();
  updateToolbar();
  show();
  raise();
  activateWindow();
  setFocus();
  updateSelection(selection_);
}

void ScreenSelectionOverlay::beginScreenshot(QScreen* target, const QImage& source) {
  mode_ = Mode::Screenshot;
  stroke_.tool = ScreenshotEditor::Select;
  recording_ = false;
  starting_ = false;
  countdownValue_ = 0;
  countdownTimer_->stop();
  durationTimer_->stop();
  durationLabel_->hide();
  setAttribute(Qt::WA_TransparentForMouseEvents, false);
#ifdef Q_OS_MACOS
  setScreenRecordingOverlayClickThrough(winId(), false);
#endif
  if (!target) target = QGuiApplication::primaryScreen();
  if (!target) {
    cancel();
    return;
  }
  targetScreen_ = target;
  setGeometry(target->geometry());
  editor_.reset(source, target->geometry().size());
  selection_ = {};
  updateToolbar();
  show();
  raise();
  activateWindow();
  setFocus();
  update();
}

void ScreenSelectionOverlay::finishScreenshot() {
  if (mode_ != Mode::Screenshot || selection_.isEmpty()) return;
  const QImage image = editor_.selection(selection_);
  if (!image.isNull()) emit screenshotRequested(image);
}

void ScreenSelectionOverlay::undo() {
  editor_.undo();
  undoButton_->setEnabled(editor_.canUndo());
  update();
}

void ScreenSelectionOverlay::setPaused(bool paused) {
  if (!recording_ || paused_ == paused) return;
  if (paused)
    elapsedMs_ += duration_.elapsed();
  else
    duration_.restart();
  paused_ = paused;
  pauseButton_->setText(paused ? tr("继续") : tr("暂停"));
  updateToolbar();
}

void ScreenSelectionOverlay::setStarting(bool starting) {
  starting_ = starting;
  updateToolbar();
  // Flush window visibility before the independent capture thread starts.
  if (starting && hideMask_) {
    hide();
    QGuiApplication::sync();
    return;
  }
  // Switch to the recording mask before WGC can produce its first frame.
  // repaint() is intentional here: update() alone may run after capture starts.
  repaint();
}

void ScreenSelectionOverlay::setRecording(bool recording) {
  starting_ = false;
  recording_ = recording;
  if (recording_) {
    // ScreenCaptureKit excludes this overlay from the stream, so retain the
    // local selection boundary and surrounding mask while recording.
    sizeLabel_->hide();
    paused_ = false;
    elapsedMs_ = 0;
    duration_.restart();
    durationTimer_->start();
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
#ifdef Q_OS_MACOS
    setScreenRecordingOverlayClickThrough(winId(), true);
#endif
#ifdef Q_OS_WIN
    const HWND handle = reinterpret_cast<HWND>(winId());
    SetWindowLongPtrW(handle, GWL_EXSTYLE,
                      GetWindowLongPtrW(handle, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
#endif
    if (!hideMask_) {
      show();
      raise();
    }
  } else {
    durationTimer_->stop();
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
#ifdef Q_OS_MACOS
    setScreenRecordingOverlayClickThrough(winId(), false);
#endif
    hideMask_ = false;
#if defined(ASTER_X11) || defined(Q_OS_WIN)
    pauseShortcut_->setSequence({});
    stopShortcut_->setSequence({});
    hideToolbar_ = false;
#endif
    selection_ = {};
    toolbarWindow_->hide();
    hide();
  }
  updateToolbar();
  update();
}

void ScreenSelectionOverlay::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  if (mode_ == Mode::Screenshot) {
    if (drawing_)
      p.drawImage(rect(), editor_.preview(stroke_));
    else
      p.drawImage(rect(), editor_.image());
  }
  if ((recording_ || starting_) && !options_.fullScreen) {
    // Keep the selected area transparent and its surrounding mask visible
    // throughout recording; only the resize affordances disappear.
    QPainterPath shaded;
    shaded.addRect(rect());
    shaded.addRect(selection_);
    p.fillPath(shaded, QColor(0, 0, 0, 105));
    p.setPen(QPen(QColor("#5b73ff"), 2));
    p.drawRect(selection_.adjusted(1, 1, -1, -1));
  } else if (recording_ || starting_) {
    // Full-screen recording has no visible selection decoration.
  } else if (!selection_.isNull()) {
    QPainterPath shaded;
    shaded.addRect(rect());
    shaded.addRect(selection_);
    p.fillPath(shaded, QColor(0, 0, 0, 105));
    // Use a 2px selection stroke. The control points are
    // deliberately smaller (10px diameter) than the previous 14px ones.
    p.setPen(QPen(QColor("#5b73ff"), 2));
    p.drawRect(selection_.adjusted(1, 1, -1, -1));
    p.setBrush(QColor("#5b73ff"));
    p.setPen(QPen(Qt::white, 1));
    for (const QPoint& pt :
         {selection_.topLeft(), QPoint(selection_.center().x(), selection_.top()),
          selection_.topRight(), QPoint(selection_.left(), selection_.center().y()),
          QPoint(selection_.right(), selection_.center().y()), selection_.bottomLeft(),
          QPoint(selection_.center().x(), selection_.bottom()), selection_.bottomRight()})
      p.drawEllipse(pt, 5, 5);
  } else {
    p.fillRect(rect(), QColor(0, 0, 0, 105));
    p.setPen(Qt::white);
    p.drawText(QPoint(22, 35), mode_ == Mode::Screenshot
                                   ? tr("Drag to select a screenshot area · Esc to cancel")
                                   : tr("Drag to select a recording area · Esc to cancel"));
  }
  if (countdownValue_ > 0) {
    const QPoint center = selection_.isNull() ? rect().center() : selection_.center();
    p.setBrush(QColor(20, 22, 27, 205));
    p.setPen(Qt::NoPen);
    p.drawEllipse(center, 74, 74);
    p.setPen(Qt::white);
    p.setFont(QFont(font().family(), 62, QFont::Bold));
    p.drawText(QRect(center.x() - 74, center.y() - 74, 148, 148), Qt::AlignCenter,
               QString::number(countdownValue_));
  }
}

void ScreenSelectionOverlay::mousePressEvent(QMouseEvent* event) {
  // Selection is immutable once capture
  // begins so the visible boundary always represents the encoded rectangle.
  if (!recording_ && countdownValue_ == 0 && event->button() == Qt::RightButton) {
    cancel();
    return;
  }
  if (recording_ || starting_ || countdownValue_ > 0 || event->button() != Qt::LeftButton) return;
  if (mode_ == Mode::Screenshot && stroke_.tool != ScreenshotEditor::Select) {
    if (!selection_.contains(event->pos())) return;
    stroke_.start = stroke_.end = event->pos();
    stroke_.text.clear();
    if (stroke_.tool == ScreenshotEditor::Text) {
      bool ok = false;
      const auto text =
          QInputDialog::getText(this, tr("添加文字"), tr("文字"), QLineEdit::Normal, {}, &ok);
      if (ok && !text.trimmed().isEmpty()) {
        stroke_.text = text;
        editor_.add(stroke_);
        undoButton_->setEnabled(true);
        update();
      }
    } else {
      drawing_ = true;
      grabMouse();
    }
    event->accept();
    return;
  }
  origin_ = event->pos();
  dragMode_ = hitTest(origin_);
  dragStartSelection_ = selection_;
  if (dragMode_ == DragMode::None) {
    selecting_ = true;
    updateSelection(QRect(origin_, QSize()));
  }
  grabMouse();
  event->accept();
}
void ScreenSelectionOverlay::mouseMoveEvent(QMouseEvent* event) {
  if (mode_ == Mode::Screenshot && stroke_.tool != ScreenshotEditor::Select) {
    setCursor(stroke_.tool == ScreenshotEditor::Text ? Qt::IBeamCursor : Qt::CrossCursor);
    if (drawing_) {
      stroke_.end = QPoint(qBound(selection_.left(), event->pos().x(), selection_.right()),
                           qBound(selection_.top(), event->pos().y(), selection_.bottom()));
      update();
    }
    return;
  }
  if (selecting_)
    updateSelection(QRect(origin_, event->pos()).normalized());
  else if (dragMode_ != DragMode::None) {
    updateSelection(resizedSelection(event->pos()));
    switch (dragMode_) {
      case DragMode::Move:
        setCursor(Qt::SizeAllCursor);
        break;
      case DragMode::Top:
      case DragMode::Bottom:
        setCursor(Qt::SizeVerCursor);
        break;
      case DragMode::Left:
      case DragMode::Right:
        setCursor(Qt::SizeHorCursor);
        break;
      case DragMode::TopLeft:
      case DragMode::BottomRight:
        setCursor(Qt::SizeFDiagCursor);
        break;
      case DragMode::TopRight:
      case DragMode::BottomLeft:
        setCursor(Qt::SizeBDiagCursor);
        break;
      case DragMode::None:
        break;
    }
  } else {
    const auto mode = hitTest(event->pos());
    switch (mode) {
      case DragMode::Move:
        setCursor(Qt::SizeAllCursor);
        break;
      case DragMode::Top:
      case DragMode::Bottom:
        setCursor(Qt::SizeVerCursor);
        break;
      case DragMode::Left:
      case DragMode::Right:
        setCursor(Qt::SizeHorCursor);
        break;
      case DragMode::TopLeft:
      case DragMode::BottomRight:
        setCursor(Qt::SizeFDiagCursor);
        break;
      case DragMode::TopRight:
      case DragMode::BottomLeft:
        setCursor(Qt::SizeBDiagCursor);
        break;
      case DragMode::None:
        setCursor(Qt::CrossCursor);
        break;
    }
  }
}
void ScreenSelectionOverlay::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || recording_ || starting_) return;
  releaseMouse();
  if (drawing_) {
    mouseMoveEvent(event);
    drawing_ = false;
    if (stroke_.start != stroke_.end) {
      editor_.add(stroke_);
      undoButton_->setEnabled(true);
    }
    update();
    return;
  }
  if (selecting_ || dragMode_ != DragMode::None) mouseMoveEvent(event);
  selecting_ = false;
  dragMode_ = DragMode::None;
  const int minimum = mode_ == Mode::Screenshot ? 1 : 92;
  if (selection_.width() < minimum || selection_.height() < minimum)
    updateSelection({});
  else
    mouseMoveEvent(event);
}

void ScreenSelectionOverlay::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) {
    cancel();
    return;
  }
  if (mode_ == Mode::Screenshot) {
    if (event->matches(QKeySequence::Undo)) {
      undo();
      return;
    }
    if (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return ||
        event->matches(QKeySequence::Copy)) {
      finishScreenshot();
      return;
    }
  }
  QWidget::keyPressEvent(event);
}
void ScreenSelectionOverlay::resizeEvent(QResizeEvent*) {
  updateToolbar();
}
void ScreenSelectionOverlay::closeEvent(QCloseEvent* event) {
  event->ignore();
  cancel();
}
QRect ScreenSelectionOverlay::selection() const {
  return selection_;
}
void ScreenSelectionOverlay::updateSelection(const QRect& rect) {
  selection_ = rect.intersected(this->rect());
  if (!selection_.isNull()) {
    sizeLabel_->setText(QString("%1 × %2").arg(selection_.width()).arg(selection_.height()));
    sizeLabel_->adjustSize();
    sizeLabel_->move(selection_.left(), qMax(8, selection_.top() - sizeLabel_->height() - 8));
    sizeLabel_->show();
  } else
    sizeLabel_->hide();
  updateToolbar();
  update();
}
void ScreenSelectionOverlay::updateToolbar() {
  bool ready = !selection_.isEmpty() && !countdownValue_;
#if defined(ASTER_X11) || defined(Q_OS_WIN)
  ready = ready && !hideToolbar_;
#endif
  toolbarWindow_->setVisible(ready);
  if (!ready) return;
  tools_->setVisible(mode_ == Mode::Screenshot);
  pauseButton_->setVisible(recording_);
  cancelButton_->setVisible(!recording_);
  actionButton_->setEnabled(!starting_);
  durationLabel_->setVisible(mode_ == Mode::Recording);
  if (mode_ == Mode::Screenshot) {
    actionButton_->setText(QString());
    actionButton_->setToolTip(tr("保存并复制 (Enter)"));
    actionButton_->setIcon(QIcon(":/player-icons/screenshot-copy.svg"));
    actionButton_->setIconSize(QSize(18, 18));
    actionButton_->setFixedSize(28, 24);
    actionButton_->setStyleSheet(
        "QPushButton { background: transparent; border: none; border-radius: 6px; } "
        "QPushButton:hover { background: #eef1f7; } QPushButton:pressed { background: #e0e5ee; }");
  } else {
    actionButton_->setIcon(QIcon());
    actionButton_->setText(starting_
                               ? tr("Preparing…")
                               : (recording_ ? tr("■  Stop recording") : tr("▶  Start recording")));
    // Use an 86×24 minimum button for Chinese labels, but grow only when a
    // translated label actually needs more room.
    const int actionWidth =
        qMax(86, actionButton_->fontMetrics().horizontalAdvance(actionButton_->text()) + 18);
    actionButton_->setFixedSize(actionWidth, 24);
    actionButton_->setStyleSheet(
        recording_
            ? "QPushButton { background: #ef5a5a; color: white; border: none; border-radius: 6px; "
              "padding: 0 9px; font-size: 12px; font-weight: 600; } QPushButton:hover { "
              "background: #dd4c4c; } QPushButton:pressed { background: #c63f3f; }"
            : "QPushButton { background: #5b73ff; color: white; border: none; border-radius: 6px; "
              "padding: 0 9px; font-size: 12px; font-weight: 600; } QPushButton:hover { "
              "background: #4862f4; } QPushButton:pressed { background: #3f56da; } "
              "QPushButton:disabled { background: #b8c1f5; }");
  }
  toolbar_->adjustSize();
  toolbarWindow_->resize(toolbar_->size());
  const int x =
      qBound(8, selection_.right() - toolbar_->width() + 1, width() - toolbar_->width() - 8);
  int y = selection_.bottom() + 12;
  if (y + toolbar_->height() + 8 > height()) y = selection_.top() - toolbar_->height() - 12;
  if (y < 8) y = height() - toolbar_->height() - 8;
  toolbar_->move(0, 0);
  toolbarWindow_->move(mapToGlobal(QPoint(x, y)));
  if (ready) toolbarWindow_->raise();
}
void ScreenSelectionOverlay::startCountdown() {
  if (selection_.isNull()) return;
  if (!options_.showCountdown) {
    completeCountdown();
    return;
  }
  countdownValue_ = 3;
  toolbarWindow_->hide();
  countdownTimer_->start();
  update();
}
void ScreenSelectionOverlay::completeCountdown() {
  countdownTimer_->stop();
  countdownValue_ = 0;
  if (!targetScreen_) {
    cancel();
    return;
  }
#if defined(ASTER_X11) || defined(Q_OS_WIN)
  updateToolbar();
#ifdef Q_OS_WIN
  hideMask_ = !ScreenCaptureSource::excludeWindows(winId(), toolbarId());
#else
  hideMask_ = true;
#endif
  if (hideMask_) {
    const QRect localToolbar(mapFromGlobal(toolbarWindow_->pos()), toolbarWindow_->size());
    hideToolbar_ = selection_.intersects(localToolbar);
    const bool canPause = pauseShortcut_->setSequence(QKeySequence("Ctrl+Alt+Shift+P"));
    const bool canStop = stopShortcut_->setSequence(QKeySequence("Ctrl+Alt+Shift+X"));
    if (hideToolbar_ && !(canPause && canStop)) {
      QMessageBox::information(this, tr("录屏快捷键"),
                               tr("录屏快捷键已被占用。请释放 Ctrl+Alt+Shift+P 和 "
                                  "Ctrl+Alt+Shift+X，或缩小录制区域以显示控制栏。"));
      cancel();
      return;
    }
#ifdef Q_OS_WIN
    if (hideToolbar_) {
      const auto choice = QMessageBox::information(
          this, tr("录屏快捷键"),
          tr("当前系统需要隐藏控制栏。用 Ctrl+Alt+Shift+P 暂停或继续，Ctrl+Alt+Shift+X 停止。"),
          QMessageBox::Ok | QMessageBox::Cancel);
      if (choice != QMessageBox::Ok) {
        cancel();
        return;
      }
    }
#endif
  }
#endif
  emit recordingRequested(targetScreen_, selection_, options_);
  update();
}
void ScreenSelectionOverlay::cancel() {
  countdownTimer_->stop();
  durationTimer_->stop();
  toolbarWindow_->hide();
  hide();
  if (recording_)
    emit stopRequested();
  else
    emit cancelled();
}

ScreenSelectionOverlay::DragMode ScreenSelectionOverlay::hitTest(const QPoint& point) const {
  if (selection_.isNull()) return DragMode::None;
  // Leave a draggable interior even when capturing a small icon.
  const int kGrip = qMin(10, qMin(selection_.width(), selection_.height()) / 4);
  const bool left = qAbs(point.x() - selection_.left()) <= kGrip;
  const bool right = qAbs(point.x() - selection_.right()) <= kGrip;
  const bool top = qAbs(point.y() - selection_.top()) <= kGrip;
  const bool bottom = qAbs(point.y() - selection_.bottom()) <= kGrip;
  if (left && top) return DragMode::TopLeft;
  if (right && top) return DragMode::TopRight;
  if (left && bottom) return DragMode::BottomLeft;
  if (right && bottom) return DragMode::BottomRight;
  if (top && point.x() >= selection_.left() && point.x() <= selection_.right())
    return DragMode::Top;
  if (bottom && point.x() >= selection_.left() && point.x() <= selection_.right())
    return DragMode::Bottom;
  if (left && point.y() >= selection_.top() && point.y() <= selection_.bottom())
    return DragMode::Left;
  if (right && point.y() >= selection_.top() && point.y() <= selection_.bottom())
    return DragMode::Right;
  if (selection_.contains(point)) return DragMode::Move;
  return DragMode::None;
}

QRect ScreenSelectionOverlay::resizedSelection(const QPoint& point) const {
  const int kMinSize = mode_ == Mode::Screenshot ? 0 : 91;
  QRect result = dragStartSelection_;
  const QPoint delta = point - origin_;
  if (dragMode_ == DragMode::Move) result.translate(delta);
  if (dragMode_ == DragMode::Left || dragMode_ == DragMode::TopLeft ||
      dragMode_ == DragMode::BottomLeft)
    result.setLeft(qMin(result.right() - kMinSize, dragStartSelection_.left() + delta.x()));
  if (dragMode_ == DragMode::Right || dragMode_ == DragMode::TopRight ||
      dragMode_ == DragMode::BottomRight)
    result.setRight(qMax(result.left() + kMinSize, dragStartSelection_.right() + delta.x()));
  if (dragMode_ == DragMode::Top || dragMode_ == DragMode::TopLeft ||
      dragMode_ == DragMode::TopRight)
    result.setTop(qMin(result.bottom() - kMinSize, dragStartSelection_.top() + delta.y()));
  if (dragMode_ == DragMode::Bottom || dragMode_ == DragMode::BottomLeft ||
      dragMode_ == DragMode::BottomRight)
    result.setBottom(qMax(result.top() + kMinSize, dragStartSelection_.bottom() + delta.y()));
  if (dragMode_ == DragMode::Move) {
    if (result.left() < 0) result.moveLeft(0);
    if (result.top() < 0) result.moveTop(0);
    if (result.right() >= width()) result.moveRight(width() - 1);
    if (result.bottom() >= height()) result.moveBottom(height() - 1);
  }
  return result.intersected(rect());
}
