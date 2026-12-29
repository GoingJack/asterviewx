#include "ScreenSelectionOverlay.h"

#include "AppToolTip.h"
#include "GlobalShortcut.h"
#include "ScreenCaptureSource.h"
#include "ScreenshotPicker.h"
#include "ScreenshotToolbar.h"
#include "ScrollCapturePanel.h"

#include <QCloseEvent>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QStyle>
#include <QTextDocument>
#include <QTimer>
#include <QWheelEvent>
#include <QWindow>

#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#ifdef Q_OS_MACOS
#include "ClipboardPlatform.h"
#include <QHideEvent>

void prepareMacSelectionWindow(WId windowId, bool screenshot);
QSize macSelectionDisplaySize(QRect geometry);
int macSelectionTopInset(QPoint origin);
void setMacSelectionLevel(WId windowId, bool screenshot);
void setScreenRecordingOverlayClickThrough(WId windowId, bool enabled);
#endif

namespace {
const Qt::WindowFlags recordingToolFlags =
    Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;
}  // namespace

// Only the small native-pixel sample is copied while the pointer moves.
// Like the toolbar, this widget is never part of the exported image.
class ScreenshotLoupe final : public QWidget {
 public:
  explicit ScreenshotLoupe(QWidget* parent) : QWidget(parent) {
    setObjectName("screenshotLoupe");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFixedSize(145, 138);
    hide();
  }

  void sample(const QImage& image, QPointF position, QSizeF canvas) {
    if (image.isNull() || !QRectF(QPointF(), canvas).contains(position)) {
      hide();
      return;
    }
    const int x = qMin(image.width() - 1, int(position.x() * image.width() / canvas.width()));
    const int y = qMin(image.height() - 1, int(position.y() * image.height() / canvas.height()));
    pixels_ = image.copy(x - 7, y - 5, 15, 11);
    const auto anchor = position.toPoint();
    const int left = anchor.x() + width() + 24 <= canvas.width() ? anchor.x() + 18
                                                                : anchor.x() - width() - 18;
    const int top = anchor.y() + height() + 24 <= canvas.height() ? anchor.y() + 18
                                                                  : anchor.y() - height() - 18;
    move(qMax(4, left), qMax(parentWidget()->contentsRect().top() + 4, top));
    show();
    update();
  }

  QString hex() const { return pixels_.pixelColor(7, 5).name().toUpper(); }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor("#536079"));
    painter.setBrush(QColor("#1c2230"));
    painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 9, 9);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(QRect(5, 5, 135, 99), pixels_);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(Qt::black, 3));
    painter.drawRect(QRect(68, 50, 9, 9));
    painter.setPen(QPen(Qt::white, 1));
    painter.drawRect(QRect(68, 50, 9, 9));
    painter.setPen(QColor("#9ca8bf"));
    painter.setBrush(pixels_.pixelColor(7, 5));
    painter.drawRoundedRect(QRect(10, 113, 16, 16), 4, 4);
    QFont font = painter.font();
    font.setPixelSize(13);
    painter.setFont(font);
    painter.setPen(QColor("#f1f3ff"));
    painter.drawText(QRect(33, 105, 78, 31), Qt::AlignVCenter, hex());
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#384460"));
    painter.drawRoundedRect(QRect(114, 111, 21, 20), 4, 4);
    painter.setPen(Qt::white);
    painter.drawText(QRect(114, 111, 21, 20), Qt::AlignCenter, "C");
  }

 private:
  QImage pixels_;
};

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
  sizeLabel_->setObjectName("selectionSize");
  sizeLabel_->hide();
  // Recording needs a separate native window when the mask is click-through.
  toolbarWindow_ = new QWidget(nullptr, recordingToolFlags);
  toolbarWindow_->setAttribute(Qt::WA_TranslucentBackground);
  toolbarWindow_->setAttribute(Qt::WA_ShowWithoutActivating);
  toolbarWindow_->setAttribute(Qt::WA_NoMousePropagation);
  toolbar_ = new QWidget(toolbarWindow_);
  toolbar_->setObjectName("captureToolbar");
  toolbar_->setAttribute(Qt::WA_StyledBackground);
  auto* layout = new QHBoxLayout(toolbar_);
  layout->setContentsMargins(8, 6, 8, 6);
  layout->setSpacing(8);
  cancelButton_ = new QPushButton(toolbar_);
  cancelButton_->setIcon(QIcon(":/player-icons/screenshot-close.svg"));
  cancelButton_->setIconSize(QSize(18, 18));
  cancelButton_->setToolTip(tr("Cancel (Esc)"));
  cancelButton_->setFixedSize(30, 30);
  durationLabel_ = new QLabel("00:00 / 30:00", toolbar_);
  actionButton_ = new QPushButton(toolbar_);
  actionButton_->setObjectName("captureAction");
  pauseButton_ = new QPushButton(tr("Pause"), toolbar_);
  pauseButton_->setObjectName("pauseRecording");
  connect(pauseButton_, &QPushButton::clicked, this, [this] { emit pauseRequested(!paused_); });
  layout->addWidget(cancelButton_);
  layout->addWidget(durationLabel_);
  layout->addWidget(pauseButton_);
  layout->addWidget(actionButton_);
  for (auto* button : toolbar_->findChildren<QPushButton*>())
    button->setCursor(Qt::PointingHandCursor);
  toolbarWindow_->hide();
  connect(cancelButton_, &QPushButton::clicked, this, &ScreenSelectionOverlay::cancel);
  connect(actionButton_, &QPushButton::clicked, this, [this] {
    if (recording_) {
      emit stopRequested();
    } else {
      startCountdown();
    }
  });

  // A child widget cannot slip behind the topmost canvas when it gains focus.
  screenshotTools_ = new ScreenshotToolbar(this);
  loupe_ = new ScreenshotLoupe(this);
  textEdit_ = new QPlainTextEdit(this);
  textEdit_->setObjectName("annotationText");
  textEdit_->setPlaceholderText(tr("Type here"));
  textEdit_->setLineWrapMode(QPlainTextEdit::NoWrap);
  textEdit_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  textEdit_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  textEdit_->setAttribute(Qt::WA_NoMousePropagation);
  textEdit_->document()->setDocumentMargin(0);
  textEdit_->installEventFilter(this);
  textEdit_->hide();
  connect(textEdit_, &QPlainTextEdit::textChanged, this, &ScreenSelectionOverlay::layoutText);
  connect(screenshotTools_, &ScreenshotToolbar::dragRequested,
          this, &ScreenSelectionOverlay::moveScreenshotToolbar);
  connect(screenshotTools_, &ScreenshotToolbar::toolChanged, this, [this] {
    finishText(true);
    setCanvasCursor(screenshotTools_->tool() == ScreenshotEditor::Text
                        ? Qt::IBeamCursor : Qt::CrossCursor);
    setFocus(Qt::MouseFocusReason);
    updateToolbar();
    if (reviewScroll_) update();
  });
  connect(screenshotTools_, &ScreenshotToolbar::styleChanged, this, [this] {
    if (textEdit_->isVisible()) {
      stroke_.style = screenshotTools_->styleForTool();
      layoutText();
    }
    updateToolbar();
  });
  connect(screenshotTools_, &ScreenshotToolbar::undoRequested, this, &ScreenSelectionOverlay::undo);
  connect(screenshotTools_, &ScreenshotToolbar::redoRequested, this, &ScreenSelectionOverlay::redo);
  connect(screenshotTools_, &ScreenshotToolbar::scrollRequested, this,
          &ScreenSelectionOverlay::startScrolling);
  connect(screenshotTools_, &ScreenshotToolbar::copyRequested, this, [this] { finishScreenshot(); });
  connect(screenshotTools_, &ScreenshotToolbar::saveAsRequested, this,
          [this] { finishScreenshot(Output::SaveAs); });
  connect(screenshotTools_, &ScreenshotToolbar::pinRequested, this,
          [this] { finishScreenshot(Output::Pin); });
  connect(screenshotTools_, &ScreenshotToolbar::ocrRequested, this,
          [this] { finishScreenshot(Output::Ocr); });
  connect(screenshotTools_, &ScreenshotToolbar::cancelRequested, this, &ScreenSelectionOverlay::cancel);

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
  resetScrolling();
  resetDesktop();
  mode_ = Mode::Recording;
  hoverRect_ = {};
  screenshotTools_->hide();
  loupe_->hide();
  textEdit_->hide();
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
  restoreFocus_ = {};
  setContentsMargins(0, 0, 0, 0);
  prepareMacSelectionWindow(winId(), false);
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

void ScreenSelectionOverlay::beginScreenshot(QScreen* target, const QImage& source, bool detectRegions,
                                             ScreenshotUnit unit) {
  if (!target) target = QGuiApplication::primaryScreen();
  if (!target) return cancel();
  beginDesktopScreenshot({{target, target->geometry(), source}}, detectRegions, unit);
}

void ScreenSelectionOverlay::resetDesktop() {
  releaseCanvasMouse();
  toolbarSurface_ = -1;
  if (surfaces_.isEmpty()) {
    delete picker_;
  } else {
    // Shared controls can be children of any of the display windows.
    screenshotTools_->setParent(this);
    textEdit_->setParent(this);
    loupe_->setParent(this);
    sizeLabel_->setParent(this);
    for (const auto& surface : surfaces_) {
      delete surface.picker;
      if (surface.window == this) continue;
      surface.window->removeEventFilter(this);
      surface.window->hide();
      surface.window->deleteLater();
    }
    surfaces_.clear();
    desktop_ = {};
    activeSurface_ = textSurface_ = 0;
  }
  picker_ = nullptr;
}

void ScreenSelectionOverlay::beginDesktopScreenshot(QVector<ScreenshotDesktop::Frame> frames,
                                                     bool detectRegions, ScreenshotUnit unit) {
  resetScrolling();
  resetDesktop();
  mode_ = Mode::Screenshot;
  hoverRect_ = {};
  pendingRect_ = {};
  toolbarWindow_->hide();
  textEdit_->hide();
  selection_ = {};
  stroke_ = {};
  drawing_ = selecting_ = false;
  dragMode_ = DragMode::None;
  screenshotTools_->reset();
  recording_ = false;
  starting_ = false;
  countdownValue_ = 0;
  countdownTimer_->stop();
  durationTimer_->stop();
  durationLabel_->hide();
  setAttribute(Qt::WA_TransparentForMouseEvents, false);
#ifdef Q_OS_MACOS
  // A physical click can activate the process even on a nonactivating panel.
  restoreFocus_ = ClipboardPlatform::popupFocusRestorer();
#endif
  if (frames.isEmpty()) return cancel();
  const auto platform = QGuiApplication::platformName();
  for (auto& frame : frames) {
    if (!frame.screen || frame.geometry.isEmpty() || frame.image.isNull()) return cancel();
#ifdef Q_OS_WIN
    // A full Windows grab carries native pixels and the scale at capture time.
    // Keep the desktop origin, but never give a physical size to setGeometry:
    // Qt would scale it again when creating the overlay's native window.
    if (platform == "windows" && frame.image.devicePixelRatio() != 1)
      frame.geometry.setSize(frame.image.size() / frame.image.devicePixelRatio());
#endif
  }

  const auto& first = frames.first();
  targetScreen_ = first.screen;
  sizeFormat_ = {unit, {qreal(first.image.width()) / first.geometry.width(),
                        qreal(first.image.height()) / first.geometry.height()}};
  const bool multi = frames.size() > 1;
  if (multi) {
    editor_ = {};
    QVector<QSize> systemSizes;
    for (const auto& frame : frames) {
      if (platform == "windows" || platform == "xcb") systemSizes.append(frame.image.size());
#ifdef Q_OS_MACOS
      // macOS desktop origins are in AppKit points, including on Retina.
      if (platform == "cocoa") systemSizes.append(macSelectionDisplaySize(frame.geometry));
#endif
    }
    if (!desktop_.reset(frames, systemSizes)) return cancel();
  } else {
    editor_.reset(first.image, first.geometry.size());
  }

  // Use a separate native window on each screen. A single spanning window
  // can be clipped by macOS Spaces or scaled to the wrong display's DPI.
  for (int i = 0; i < frames.size(); ++i) {
    const auto& frame = frames[i];
    auto* view = i == 0 ? this : new QWidget(this, windowFlags());
    // Use the canvas scale and safe area for hints. A standalone tooltip
    // window can be assigned to the primary screen at fractional scales.
    if (multi) AppToolTip::embedIn(view);
    if (i > 0) {
      view->setObjectName("screenshotSurface");
      view->setProperty("surfaceIndex", i);
      view->setAttribute(Qt::WA_TranslucentBackground);
      view->setAttribute(Qt::WA_ShowWithoutActivating);
      view->setMouseTracking(true);
      view->setCursor(Qt::CrossCursor);
    }
    // Create a single Windows overlay directly at its final size.
    if (multi || platform != "windows") {
      view->winId();
      view->windowHandle()->setScreen(frame.screen);
    }
#ifdef Q_OS_MACOS
    prepareMacSelectionWindow(view->winId(), true);
#endif
    auto windowGeometry = frame.geometry;
    QSizeF imageSize = frame.geometry.size();
#ifdef Q_OS_WIN
    // A 1280 x 720 monitor at 175% rounds to 731 x 411 points, which
    // only covers 1279 x 719 pixels. Pad the HWND, never the selection.
    const auto scale = frame.image.devicePixelRatio();
    if (multi && platform == "windows" && scale != 1) {
      imageSize = QSizeF(frame.image.size()) / scale;
      const auto pixels = windowGeometry.size() * scale;
      if (pixels.width() < frame.image.width()) windowGeometry.adjust(0, 0, 1, 0);
      if (pixels.height() < frame.image.height()) windowGeometry.adjust(0, 0, 0, 1);
    }
#endif
    view->setGeometry(windowGeometry);
#ifdef Q_OS_MACOS
    // The image still covers the entire screen. Keep only controls and
    // hints clear of the camera housing on notched displays.
    view->setContentsMargins(0, macSelectionTopInset(frame.geometry.topLeft()), 0, 0);
#endif
    auto* picker = detectRegions
        ? new ScreenshotPicker(frame.screen, frame.geometry, frame.image.size(), this) : nullptr;
    if (picker) {
      connect(picker, &ScreenshotPicker::changed, this, [this, picker] {
        if (picker == picker_) refreshCandidate();
      });
    }
    if (i == 0) picker_ = picker;
    if (multi) surfaces_.append(Surface{frame.screen, view, frame.geometry, imageSize, picker});
  }

  if (multi) {
    // Frozen images and native window positions go stale on hot unplug.
    auto* context = surfaces_[1].window;
    const auto invalidate = [this, context] {
      if (surfaces_.size() > 1 && surfaces_[1].window == context && isVisible()) cancel();
    };
    connect(qGuiApp, &QGuiApplication::screenRemoved, context, invalidate);
    for (const auto& surface : surfaces_) {
      connect(surface.screen, &QScreen::geometryChanged, context, invalidate);
    }
  }
  updateSelection({});
  const auto cursor = QCursor::pos();
  updateHover(multi ? desktopPosition(cursor) : QPointF(cursor - first.geometry.topLeft()));
  for (int i = 1; i < surfaces_.size(); ++i) {
    surfaces_[i].window->installEventFilter(this);
    surfaces_[i].window->show();
  }
  show();
#ifndef Q_OS_MACOS
  // On Cocoa, raise() brings the whole application to the foreground.
  raise();
  activateWindow();
#endif
  setFocus();
  update();
}

void ScreenSelectionOverlay::finishScreenshot(Output output) {
  if (mode_ != Mode::Screenshot || scrollPanel_ || selection_.isEmpty() || drawing_ || selecting_) return;
  finishText(true);
  const QImage image = selectedImage();
  if (image.isNull()) {
    AppToolTip::showText(screenshotTools_, tr("Choose a smaller area that includes a display."),
                         AppToolTip::Placement::Above);
    return;
  }
#ifdef Q_OS_MACOS
  // These actions open a new window that should keep keyboard focus.
  if (output == Output::Pin || output == Output::Ocr) restoreFocus_ = {};
#endif
  if (output == Output::Pin) {
    const int anchor = qMax(0, desktop_.at(selection_.topLeft()));
    QRect geometry = selection_.translated(surfaces_.isEmpty() ? mapToGlobal(QPoint()) : globalOrigin(anchor));
    if (reviewScroll_) {
      const auto bounds = selection_.size().boundedTo(size() * .85);
      geometry.setSize(selection_.size().scaled(bounds, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
      geometry.moveCenter(mapToGlobal(rect().center()));
    }
    emit screenshotPinRequested(image, geometry);
  } else if (output == Output::SaveAs) {
#ifdef Q_OS_MACOS
    // The native save panel runs at NSModalPanelWindowLevel. Let it
    // receive clicks, then cover the Dock again if the user cancels.
    QPointer<ScreenSelectionOverlay> guard(this);
    setMacSelectionLevel(winId(), false);
    for (int i = 1; i < surfaces_.size(); ++i) setMacSelectionLevel(surfaces_[i].window->winId(), false);
#endif
    emit screenshotSaveAsRequested(image);
#ifdef Q_OS_MACOS
    if (guard && guard->mode_ == Mode::Screenshot) {
      setMacSelectionLevel(winId(), true);
      for (int i = 1; i < surfaces_.size(); ++i) setMacSelectionLevel(surfaces_[i].window->winId(), true);
    }
#endif
  } else if (output == Output::Ocr)
    emit screenshotOcrRequested(image);
  else
    emit screenshotRequested(image);
}

void ScreenSelectionOverlay::updateHistory() {
  if (surfaces_.isEmpty()) screenshotTools_->setHistory(editor_.canUndo(), editor_.canRedo());
  else screenshotTools_->setHistory(desktop_.canUndo(), desktop_.canRedo());
  updateCanvas();
}

void ScreenSelectionOverlay::undo() {
  finishText(true);
  if (surfaces_.isEmpty()) editor_.undo();
  else desktop_.undo();
  updateHistory();
}

void ScreenSelectionOverlay::redo() {
  finishText(true);
  if (surfaces_.isEmpty()) editor_.redo();
  else desktop_.redo();
  updateHistory();
}

void ScreenSelectionOverlay::startStroke(const QPoint& position) {
  using Editor = ScreenshotEditor;
  stroke_ = {};
  stroke_.tool = screenshotTools_->tool();
  stroke_.style = screenshotTools_->styleForTool();
  stroke_.clip = selection_;
  stroke_.start = stroke_.end = position;
  if (stroke_.tool == Editor::Number) {
    addStroke();
    updateHistory();
  } else if (stroke_.tool == Editor::Text) {
    textSurface_ = activeSurface_;
    textEdit_->setParent(surfaceWindow(textSurface_));
    textEdit_->clear();
    textEdit_->show();
    layoutText();
    textEdit_->raise();
    textEdit_->setFocus(Qt::MouseFocusReason);
  } else {
    drawing_ = true;
    surfaceWindow(activeSurface_)->grabMouse();
  }
}

void ScreenSelectionOverlay::updateStroke(const QPoint& position, Qt::KeyboardModifiers modifiers) {
  QPoint point = position;
  if (modifiers.testFlag(Qt::ShiftModifier)) {
    const QPoint delta = position - stroke_.start;
    if (stroke_.tool == ScreenshotEditor::Rectangle || stroke_.tool == ScreenshotEditor::Ellipse) {
      const int side = qMax(qAbs(delta.x()), qAbs(delta.y()));
      point = stroke_.start + QPoint(delta.x() < 0 ? -side : side, delta.y() < 0 ? -side : side);
    } else if (stroke_.tool == ScreenshotEditor::Line || stroke_.tool == ScreenshotEditor::Arrow) {
      constexpr double step = 3.14159265358979323846 / 4;
      const double angle = qRound(std::atan2(delta.y(), delta.x()) / step) * step;
      const double length = std::hypot(delta.x(), delta.y());
      point = stroke_.start + QPoint(qRound(length * std::cos(angle)), qRound(length * std::sin(angle)));
    }
  }
  point.setX(qBound(selection_.left(), point.x(), selection_.right()));
  point.setY(qBound(selection_.top(), point.y(), selection_.bottom()));
  if (point == stroke_.end) return;
  if (stroke_.tool == ScreenshotEditor::Pen || stroke_.tool == ScreenshotEditor::Highlighter)
    stroke_.points.push_back(stroke_.end);
  stroke_.end = point;
  if (surfaces_.isEmpty()) update(selection_.translated(canvasOrigin()));
  else updateCanvas();
}

void ScreenSelectionOverlay::layoutText() {
  if (textEdit_->isHidden()) return;
  QFont font = this->font();
  font.setPixelSize(ScreenshotEditor::textSize(stroke_.style.size));
  font.setBold(true);
  textEdit_->setFont(font);
  const bool light = stroke_.style.color.lightness() < 75;
  if (textEdit_->property("light").toBool() != light) {
    textEdit_->setProperty("light", light);
    textEdit_->style()->unpolish(textEdit_);
    textEdit_->style()->polish(textEdit_);
  }
  auto palette = textEdit_->palette();
  palette.setColor(QPalette::Text, stroke_.style.color);
  textEdit_->setPalette(palette);
  const QFontMetrics metrics(font);
  int w = 100;
  const auto lines = textEdit_->toPlainText().split('\n');
  for (const auto& line : lines) w = qMax(w, metrics.horizontalAdvance(line) + 24);
  const int h = int(lines.size()) * metrics.lineSpacing() + 12;
  const QRect bounds = surfaces_.isEmpty() ? selection_ : selection_.intersected(desktop_.tile(textSurface_));
  const QSize extent = QSize(w, h).boundedTo(bounds.size());
  const QPoint corner(qBound(bounds.left(), stroke_.start.x() - 3,
                             bounds.right() - extent.width() + 1),
                      qBound(bounds.top(), stroke_.start.y() - 3,
                             bounds.bottom() - extent.height() + 1));
  textOrigin_ = corner + QPoint(3, 3);
  textEdit_->setGeometry(localRect(textSurface_, QRect(corner + canvasOrigin(), extent)));
}

void ScreenSelectionOverlay::finishText(bool commit) {
  if (textEdit_->isHidden()) return;
  stroke_.text = textEdit_->toPlainText();
  stroke_.start = textOrigin_;
  textEdit_->hide();
  if (commit) addStroke();
  setFocus(Qt::OtherFocusReason);
  updateHistory();
}

bool ScreenSelectionOverlay::eventFilter(QObject* watched, QEvent* event) {
  if (watched != textEdit_) return surfaceEvent(static_cast<QWidget*>(watched), event);
  if (event->type() == QEvent::KeyPress) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Escape) {
      finishText(false);
      return true;
    }
    if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
        !key->modifiers().testFlag(Qt::ShiftModifier)) {
      finishText(true);
      return true;
    }
    if (key->matches(QKeySequence::Save) ||
        (key->modifiers() == Qt::ControlModifier && key->key() == Qt::Key_T)) {
      finishScreenshot(key->matches(QKeySequence::Save) ? Output::SaveAs : Output::Pin);
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void ScreenSelectionOverlay::setPaused(bool paused) {
  if (!recording_ || paused_ == paused) return;
  if (paused)
    elapsedMs_ += duration_.elapsed();
  else
    duration_.restart();
  paused_ = paused;
  pauseButton_->setText(paused ? tr("Resume") : tr("Pause"));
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
  paintCanvas(this, 0);
}

void ScreenSelectionOverlay::paintCanvas(QWidget* view, int index) {
  QPainter p(view);
  p.setRenderHint(QPainter::Antialiasing);
  if (scrollPanel_) {
#ifdef Q_OS_MACOS
    if (!scrollScreen_.isEmpty()) return;  // Only the controls remain in this window.
#endif
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), QColor(5, 9, 20, 116));
    p.fillRect(selection_.adjusted(-2, -2, 2, 2), Qt::transparent);
    p.setPen(QPen(QColor("#728bff"), 2));
    p.drawRect(selection_.adjusted(-3, -3, 3, 3));
    return;
  }
  if (reviewScroll_) {
    paintReview(p);
    return;
  }
  if (mode_ == Mode::Screenshot) {
    const auto& editor = surfaces_.isEmpty() ? editor_ : desktop_.editor(index);
    QRectF target(view->rect());
    if (!surfaces_.isEmpty() && surfaces_[index].imageSize != target.size()) {
      // Transparent padding neither stretches the frame nor intercepts
      // clicks on the adjacent display.
      target.setSize(surfaces_[index].imageSize);
      p.setClipRect(target);
    }
    p.drawImage(target, editor.image());
    if (drawing_) {
      if (surfaces_.isEmpty()) editor.paintPreview(p, stroke_);
      else desktop_.paintPreview(p, index, stroke_);
    }
    // Draw the one continuous selection in desktop coordinates. The window
    // clips it, so no artificial outline appears along the display seam.
    if (!surfaces_.isEmpty()) p.translate(-desktop_.tile(index).topLeft());
  }
  if ((recording_ || starting_) && !options_.fullScreen) {
    // Keep the selected area transparent and its surrounding mask visible
    // throughout recording; only the resize affordances disappear.
    QPainterPath shaded;
    shaded.addRect(canvasRect());
    shaded.addRect(selection_);
    p.fillPath(shaded, QColor(0, 0, 0, 105));
    p.setPen(QPen(QColor("#5b73ff"), 2));
    p.drawRect(selection_.adjusted(1, 1, -1, -1));
  } else if (recording_ || starting_) {
    // Full-screen recording has no visible selection decoration.
  } else if (selection_.isEmpty() && !hoverRect_.isEmpty()) {
    QPainterPath shaded;
    shaded.addRect(canvasRect());
    shaded.addRect(hoverRect_);
    p.fillPath(shaded, QColor(5, 9, 20, 115));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor("#6590ff"), 2));
    p.drawRect(hoverRect_.adjusted(1, 1, -1, -1));
  } else if (!selection_.isNull()) {
    QPainterPath shaded;
    shaded.addRect(canvasRect());
    shaded.addRect(selection_);
    p.fillPath(shaded, QColor(0, 0, 0, 105));
    // Use a 2px selection stroke. The control points are
    // deliberately smaller (10px diameter) than the previous 14px ones.
    p.setPen(QPen(QColor("#5b73ff"), 2));
    p.drawRect(selection_.adjusted(1, 1, -1, -1));
    p.setBrush(QColor("#5b73ff"));
    p.setPen(QPen(Qt::white, 1));
    const auto tl = selection_.topLeft(), tr = selection_.topRight();
    const auto bl = selection_.bottomLeft(), br = selection_.bottomRight();
    for (const QPoint& pt : {tl, desktop_.edgeCenter(QRect(tl, tr)), tr,
                             desktop_.edgeCenter(QRect(tl, bl)), desktop_.edgeCenter(QRect(tr, br)),
                             bl, desktop_.edgeCenter(QRect(bl, br)), br})
      p.drawEllipse(pt, 5, 5);
  } else {
    p.resetTransform();
    p.fillRect(view->rect(), QColor(0, 0, 0, 105));
    QFont hintFont = font();
    hintFont.setPixelSize(15);
    p.setFont(hintFont);
    const QString hint = mode_ == Mode::Screenshot
                             ? tr("Click to select · Drag for custom area · Tab for windows · C to copy color")
                             : tr("Drag to select a recording area · Esc to cancel");
    const QSize hintSize(p.fontMetrics().horizontalAdvance(hint) + 32, p.fontMetrics().height() + 16);
    const QRect badge(QPoint((view->width() - hintSize.width()) / 2, view->contentsRect().top() + 20),
                      hintSize);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(24, 28, 40, 240));
    p.drawRoundedRect(badge, 10, 10);
    p.setPen(Qt::white);
    p.drawText(badge, Qt::AlignCenter, hint);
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

void ScreenSelectionOverlay::updateHover(QPointF position) {
  hoverPosition_ = position;
  if (!surfaces_.isEmpty()) {
    loupe_->setParent(surfaceWindow(activeSurface_));
    position -= desktop_.tile(activeSurface_).topLeft();
  }
  const auto& editor = surfaces_.isEmpty() ? editor_ : desktop_.editor(activeSurface_);
  const auto canvas = surfaces_.isEmpty() ? QSizeF(size()) : surfaces_[activeSurface_].imageSize;
  loupe_->sample(editor.image(), position, canvas);
  if (picker_) picker_->track(position);
}

void ScreenSelectionOverlay::refreshCandidate() {
  if (!picker_ || selecting_ || !selection_.isEmpty()) return;
  const QRect old = hoverRect_;
  hoverRect_ = pickerRect();
  if (hoverRect_.isEmpty()) {
    sizeLabel_->hide();
  } else {
    auto* view = surfaceWindow(activeSurface_);
    sizeLabel_->setParent(view);
    const auto local = localRect(activeSurface_, hoverRect_);
    const auto size = sizeFormat_.label(picker_->pixelRect().size(), hoverRect_.size());
    const auto kind = picker_->isControl() ? tr("Control") : tr("Window");
    sizeLabel_->setText(tr("%1 · %2 · Click to select · Tab to switch").arg(kind, size));
    sizeLabel_->adjustSize();
    const int above = local.top() - sizeLabel_->height() - 7;
    const int top = view->contentsRect().top();
    int y = above >= top + 4 ? above : qMax(top + 4, local.bottom() + 8);
    if (y + sizeLabel_->height() > view->height() - 4) y = top + 8;
    const int x = qBound(4, local.left(), qMax(4, view->width() - sizeLabel_->width() - 4));
    sizeLabel_->move(x, y);
    sizeLabel_->show();
  }
  if (old.isEmpty() || hoverRect_.isEmpty()) updateCanvas();
  else if (!surfaces_.isEmpty())
    surfaceWindow(activeSurface_)->update(localRect(activeSurface_, old.united(hoverRect_)).adjusted(-2, -2, 2, 2));
  else update(old.united(hoverRect_).adjusted(-2, -2, 2, 2));
}

bool ScreenSelectionOverlay::event(QEvent* event) {
  if (event->type() == QEvent::KeyPress && picker_ && !selecting_ && selection_.isEmpty()) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
      picker_->toggleWindowOnly();
      return true;
    }
  }
  return QWidget::event(event);
}

void ScreenSelectionOverlay::mousePressEvent(QMouseEvent* event) {
  if (scrollPanel_ || recording_ || starting_ || countdownValue_ > 0) return;
  const bool screenshot = mode_ == Mode::Screenshot;
  const QPointF position = pointerPosition(event);
  if (event->button() == Qt::RightButton) {
    if (screenshot && screenshotTools_->tool() != ScreenshotEditor::Select && !drawing_)
      screenshotTools_->selectTool(ScreenshotEditor::Select);
    else if (reviewScroll_ && selection_ != canvasRect()) {
      updateSelection(canvasRect());
    } else if (screenshot && picker_ && !selection_.isEmpty() && !selecting_) {
      updateSelection({});
      setCanvasCursor(Qt::CrossCursor);
      updateHover(position);
    } else {
      cancel();
    }
    return;
  }
  if (event->button() != Qt::LeftButton) return;
  const auto point = canvasPoint(position);
  if (reviewScroll_ && (!reviewViewport().contains(event->pos()) ||
                        (!canvasRect().contains(point) && hitTest(point) == DragMode::None)))
    return;
  loupe_->hide();
  if (screenshot && screenshotTools_->tool() != ScreenshotEditor::Select) {
    if (textEdit_->isVisible()) {
      finishText(true);
      return;
    }
    if (selection_.contains(point)) startStroke(point);
    event->accept();
    return;
  }
  origin_ = point;
  dragMode_ = hitTest(origin_);
  dragStartSelection_ = selection_;
  pendingRect_ = {};
  if (picker_ && selection_.isEmpty() && !(event->modifiers() & Qt::ShiftModifier)) {
    if ((origin_ - hoverPosition_.toPoint()).manhattanLength() > 1 || picker_->canvasRect().isEmpty())
      picker_->track(localRect(activeSurface_, QRect(origin_, QSize(1, 1))).topLeft());
    pendingRect_ = pickerRect();
    pendingPixels_ = picker_->pixelRect();
  }
  if (picker_) picker_->pause();
  if (dragMode_ == DragMode::None) {
    selecting_ = true;
    if (pendingRect_.isEmpty() && !reviewScroll_) updateSelection({});
  }
  if (screenshot) updateToolbar();
  surfaceWindow(activeSurface_)->grabMouse();
  event->accept();
}
void ScreenSelectionOverlay::mouseMoveEvent(QMouseEvent* event) {
  if (scrollPanel_) return;
  const QPointF position = pointerPosition(event);
  const auto point = canvasPoint(position);
  if (mode_ == Mode::Screenshot && selection_.isEmpty() && !selecting_) {
    updateHover(position);
    return;
  }
  if (mode_ == Mode::Screenshot && screenshotTools_->tool() != ScreenshotEditor::Select) {
    if (drawing_) updateStroke(point, event->modifiers());
    return;
  }
  if (reviewPan_ && (selecting_ || dragMode_ != DragMode::None)) {
    reviewPointer_ = event->pos();
    const auto view = reviewViewport();
    if (reviewPointer_.y() <= view.top() + 16 || reviewPointer_.y() >= view.bottom() - 16) {
      if (!reviewPan_->isActive()) reviewPan_->start();
    } else {
      reviewPan_->stop();
    }
  }
  if (selecting_) {
    if ((!pendingRect_.isEmpty() || reviewScroll_) && (point - origin_).manhattanLength() < 4) return;
    pendingRect_ = {};
    updateSelection(ScreenshotEditor::dragRect(origin_, point));
  } else if (dragMode_ != DragMode::None) {
    updateSelection(resizedSelection(point));
  }
  if (!selecting_) {
    const auto mode = dragMode_ == DragMode::None ? hitTest(point) : dragMode_;
    switch (mode) {
      case DragMode::Move:
        setCanvasCursor(Qt::SizeAllCursor);
        break;
      case DragMode::Top:
      case DragMode::Bottom:
        setCanvasCursor(Qt::SizeVerCursor);
        break;
      case DragMode::Left:
      case DragMode::Right:
        setCanvasCursor(Qt::SizeHorCursor);
        break;
      case DragMode::TopLeft:
      case DragMode::BottomRight:
        setCanvasCursor(Qt::SizeFDiagCursor);
        break;
      case DragMode::TopRight:
      case DragMode::BottomLeft:
        setCanvasCursor(Qt::SizeBDiagCursor);
        break;
      case DragMode::None:
        setCanvasCursor(Qt::CrossCursor);
        break;
    }
  }
}
void ScreenSelectionOverlay::mouseReleaseEvent(QMouseEvent* event) {
  if (scrollPanel_ || event->button() != Qt::LeftButton || recording_ || starting_) return;
  releaseCanvasMouse();
  if (drawing_) {
    updateStroke(canvasPoint(pointerPosition(event)), event->modifiers());
    drawing_ = false;
    if (stroke_.start != stroke_.end || stroke_.tool == ScreenshotEditor::Pen ||
        stroke_.tool == ScreenshotEditor::Highlighter)
      addStroke();
    updateHistory();
    return;
  }
  if (!selecting_ && dragMode_ == DragMode::None) return;
  mouseMoveEvent(event);
  if (reviewPan_) reviewPan_->stop();
  selecting_ = false;
  if (!pendingRect_.isEmpty()) {
    updateSelection(pendingRect_, pendingPixels_);
    pendingRect_ = {};
  }
  dragMode_ = DragMode::None;
  const int minimum = mode_ == Mode::Screenshot ? 1 : 92;
  if (selection_.width() < minimum || selection_.height() < minimum) {
    updateSelection({});
  } else {
    if (mode_ == Mode::Screenshot) updateToolbar();
    mouseMoveEvent(event);
  }
}

void ScreenSelectionOverlay::mouseDoubleClickEvent(QMouseEvent* event) {
  if (mode_ == Mode::Screenshot && event->button() == Qt::LeftButton &&
      screenshotTools_->tool() == ScreenshotEditor::Select &&
      selection_.contains(canvasPoint(pointerPosition(event)))) {
    finishScreenshot();
    return;
  }
  QWidget::mouseDoubleClickEvent(event);
}

void ScreenSelectionOverlay::wheelEvent(QWheelEvent* event) {
  if (scrollPanel_) return;
  if (reviewScroll_ && !drawing_ && !selecting_ && dragMode_ == DragMode::None) {
    const int delta = event->pixelDelta().isNull() ? event->angleDelta().y() : event->pixelDelta().y();
    reviewScroll_->setValue(reviewScroll_->value() - delta);
    event->accept();
    return;
  }
  if (mode_ == Mode::Screenshot && !drawing_ && event->angleDelta().y()) {
    if (picker_ && selection_.isEmpty() && !selecting_)
      picker_->step(event->angleDelta().y() > 0 ? 1 : -1);
    else
      screenshotTools_->changeSize(event->angleDelta().y() > 0 ? 1 : -1);
    event->accept();
    return;
  }
  QWidget::wheelEvent(event);
}

void ScreenSelectionOverlay::keyPressEvent(QKeyEvent* event) {
  if (scrollPanel_) {
    scrollPanel_->key(event);
    return;
  }
  if (event->key() == Qt::Key_Escape) {
    if (drawing_) {
      drawing_ = false;
      releaseCanvasMouse();
      updateCanvas();
    } else {
      cancel();
    }
    return;
  }
  if (mode_ != Mode::Screenshot) {
    QWidget::keyPressEvent(event);
    return;
  }
  if (drawing_ || selecting_ || dragMode_ != DragMode::None) return;
  if (event->matches(QKeySequence::SelectAll)) {
    updateSelection(canvasRect());
    return;
  }
  if (event->key() == Qt::Key_C && event->modifiers() == Qt::NoModifier && loupe_->isVisible()) {
    emit colorPicked(loupe_->hex());
    return;
  }
  if (selection_.isEmpty()) return;
  const auto key = event->key();
  const auto mods = event->modifiers();
  if (event->matches(QKeySequence::Undo)) {
    undo();
  } else if (event->matches(QKeySequence::Redo) ||
             (key == Qt::Key_Z && mods == (Qt::ControlModifier | Qt::ShiftModifier))) {
    redo();
  } else if (event->matches(QKeySequence::Save)) {
    finishScreenshot(Output::SaveAs);
  } else if (key == Qt::Key_T && mods == Qt::ControlModifier) {
    finishScreenshot(Output::Pin);
  } else if (key == Qt::Key_E && mods == Qt::NoModifier) {
    finishScreenshot(Output::Ocr);
  } else if (key == Qt::Key_S && mods == Qt::NoModifier && !event->isAutoRepeat()) {
    startScrolling();
  } else if (reviewScroll_ && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
    reviewScroll_->triggerAction(key == Qt::Key_PageUp ? QAbstractSlider::SliderPageStepSub
                                                       : QAbstractSlider::SliderPageStepAdd);
  } else if (reviewScroll_ && (key == Qt::Key_Home || key == Qt::Key_End)) {
    reviewScroll_->setValue(key == Qt::Key_Home ? 0 : reviewScroll_->maximum());
  } else if (key == Qt::Key_Enter || key == Qt::Key_Return || event->matches(QKeySequence::Copy)) {
    finishScreenshot();
  } else if (mods == Qt::NoModifier && (key == Qt::Key_BracketLeft || key == Qt::Key_BracketRight)) {
    screenshotTools_->changeSize(key == Qt::Key_BracketRight ? 1 : -1);
  } else if ((mods == Qt::NoModifier || mods == Qt::ShiftModifier) &&
             (key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down)) {
    const QPoint step((key == Qt::Key_Right) - (key == Qt::Key_Left),
                      (key == Qt::Key_Down) - (key == Qt::Key_Up));
    QRect moved = selection_;
    if (mods == Qt::ShiftModifier) moved.setBottomRight(moved.bottomRight() + step);
    else moved.translate(step);
    // A keyboard nudge must not strand the entire selection in a desktop gap.
    if (moved.isValid() && canvasRect().contains(moved) &&
        (surfaces_.isEmpty() || desktop_.intersects(moved))) updateSelection(moved);
  } else if (mods != Qt::NoModifier || !screenshotTools_->handleToolKey(key)) {
    QWidget::keyPressEvent(event);
  }
}

void ScreenSelectionOverlay::resizeEvent(QResizeEvent*) {
  updateToolbar();
}
void ScreenSelectionOverlay::closeEvent(QCloseEvent* event) {
  event->ignore();
  cancel();
}
void ScreenSelectionOverlay::hideEvent(QHideEvent* event) {
  QWidget::hideEvent(event);
  releaseCanvasMouse();
  for (int i = 1; i < surfaces_.size(); ++i) surfaces_[i].window->hide();
#ifdef Q_OS_MACOS
  // Keep the callback if a failed long screenshot save reopens this panel.
  if (!event->spontaneous() && restoreFocus_) restoreFocus_();
#endif
}

QRect ScreenSelectionOverlay::selection() const {
  return selection_;
}
void ScreenSelectionOverlay::updateSelection(const QRect& rect, const QRect& exactPixels) {
  if (picker_) picker_->pause();
  hoverRect_ = {};
  const auto next = rect.intersected(canvasRect());
  if (next != selection_) {
    toolbarSurface_ = -1;
    screenshotTools_->resetPosition();
  }
  selection_ = next;
  selectionPixels_ = exactPixels;
  if (reviewScroll_) {
    updateToolbar();
    update();
    return;
  }
  if (!selection_.isNull()) {
    loupe_->hide();
    if (mode_ == Mode::Screenshot) {
      sizeLabel_->setText(sizeFormat_.label(selectedPixels(), selection_.size()));
    } else {
      sizeLabel_->setText(QString("%1 × %2").arg(selection_.width()).arg(selection_.height()));
      sizeLabel_->adjustSize();
      sizeLabel_->move(qMin(selection_.left(), qMax(0, width() - sizeLabel_->width() - 4)),
                       qMax(8, selection_.top() - sizeLabel_->height() - 8));
      sizeLabel_->show();
    }
  } else
    sizeLabel_->hide();
  updateToolbar();
  updateCanvas();
}
void ScreenSelectionOverlay::updateToolbar() {
  if (scrollPanel_) return;
  if (mode_ == Mode::Screenshot) {
    if (reviewScroll_) layoutReview();
    const bool resizing = dragMode_ != DragMode::None && dragMode_ != DragMode::Move;
    if (selecting_ || resizing || selection_.isEmpty()) {
      screenshotTools_->hide();
    } else {
      const int index = toolbarSurface_ >= 0 ? toolbarSurface_ : selectionSurface();
      auto* view = surfaceWindow(index);
      screenshotTools_->setParent(view);
      screenshotTools_->place(localRect(index, selection_));
    }
    if (!reviewScroll_ && !selection_.isEmpty()) placeSizeLabel();
    return;
  }
  bool ready = !selection_.isEmpty() && !countdownValue_;
#if defined(ASTER_X11) || defined(Q_OS_WIN)
  ready = ready && !hideToolbar_;
#endif
  toolbarWindow_->setVisible(ready);
  if (!ready) return;
  pauseButton_->setVisible(recording_);
  cancelButton_->setVisible(!recording_);
  actionButton_->setEnabled(!starting_);
  durationLabel_->show();
  const QString action = recording_ ? QStringLiteral("stop") : QStringLiteral("start");
  if (actionButton_->property("action").toString() != action) {
    actionButton_->setProperty("action", action);
    actionButton_->style()->unpolish(actionButton_);
    actionButton_->style()->polish(actionButton_);
    actionButton_->setIconSize(QSize(18, 18));
    actionButton_->setIcon(QIcon(recording_ ? ":/player-icons/stop.svg" : ":/player-icons/play.svg"));
  }
  actionButton_->setText(starting_ ? tr("Preparing…")
                                   : (recording_ ? tr("Stop recording") : tr("Start recording")));
  actionButton_->setFixedSize(qMax(100, actionButton_->sizeHint().width()), 30);
  toolbar_->adjustSize();
  toolbarWindow_->resize(toolbar_->size());
  const int x =
      qBound(8, selection_.right() - toolbar_->width() + 1, width() - toolbar_->width() - 8);
  int y = selection_.bottom() + 12;
  if (y + toolbar_->height() + 8 > height()) y = selection_.top() - toolbar_->height() - 12;
  if (y < 8) y = height() - toolbar_->height() - 8;
  toolbar_->move(0, 0);
  const QPoint position(x, y);
  toolbarWindow_->move(mapToGlobal(position));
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
      QMessageBox::information(this, tr("Recording shortcuts"),
                               tr("Recording shortcuts are in use. Free Ctrl+Alt+Shift+P and "
                                  "Ctrl+Alt+Shift+X or select a smaller area to keep the toolbar visible."));
      cancel();
      return;
    }
#ifdef Q_OS_WIN
    if (hideToolbar_) {
      const auto choice = QMessageBox::information(
          this, tr("Recording shortcuts"),
          tr("The recording toolbar will be hidden. Press Ctrl+Alt+Shift+P to "
             "pause or resume and Ctrl+Alt+Shift+X to stop."),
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
  resetScrolling();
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
  if (selection_.contains(point) && (!reviewScroll_ || selection_ != canvasRect()))
    return DragMode::Move;
  return DragMode::None;
}

QRect ScreenSelectionOverlay::resizedSelection(const QPoint& point) const {
  const auto canvas = canvasRect();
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
    if (result.right() >= canvas.width()) result.moveRight(canvas.right());
    if (result.bottom() >= canvas.height()) result.moveBottom(canvas.bottom());
  }
  return result.intersected(canvas);
}
