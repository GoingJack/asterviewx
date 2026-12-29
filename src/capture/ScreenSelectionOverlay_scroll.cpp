#include "ScreenSelectionOverlay.h"

#include "ui/feedback/AppToolTip.h"
#include "capture/source/ScreenCaptureSource.h"
#include "capture/screenshot/ScreenshotPicker.h"
#include "capture/screenshot/ScreenshotToolbar.h"
#include "capture/scroll/ScrollCapturePanel.h"
#include "capture/scroll/ScrollStitcher.h"

#include <QGuiApplication>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScreen>
#include <QScrollBar>
#include <QTimer>

#ifdef Q_OS_MACOS
namespace {
// Never put a native window across the scrollable part of the page. Cocoa
// can route a wheel gesture differently from a click through a visual mask.
class ScrollShade final : public QWidget {
 public:
  ScrollShade(QWidget* parent, const QRect& strip, QRect selection)
      : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                            Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint),
        border_(selection.translated(-strip.topLeft()).adjusted(-3, -3, 3, 3)) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_MacAlwaysShowToolWindow);
    setGeometry(strip);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.fillRect(rect(), QColor(5, 9, 20, 116));
    p.setPen(QPen(QColor("#728bff"), 2));
    p.drawRect(border_);
  }

 private:
  QRect border_;
};
}  // namespace
#endif

void ScreenSelectionOverlay::startScrolling() {
  if (mode_ != Mode::Screenshot || scrollPanel_ || reviewScroll_ || selection_.isEmpty() ||
      selecting_ || drawing_ || dragMode_ != DragMode::None || !targetScreen_) return;
  const auto hint = [this](const QString& text) {
    AppToolTip::showText(screenshotTools_, text, AppToolTip::Placement::Above);
  };
  const int index = desktop_.containing(selection_);
  if (!surfaces_.isEmpty() && index < 0) {
    hint(tr("Select an area on one display for scrolling."));
    return;
  }
  if (editor_.canUndo() || desktop_.canUndo() || !textEdit_->isHidden()) {
    hint(tr("Undo annotations first. You can annotate the finished image."));
    return;
  }
  const auto& editor = index < 0 ? editor_ : desktop_.editor(index);
  const auto pixels = selectionPixels_.isEmpty() ? editor.pixelRect(localRect(index, selection_))
                                                  : selectionPixels_;
  if (pixels.width() < ScrollStitcher::minWidth || pixels.height() < ScrollStitcher::minHeight) {
    hint(tr("Select a larger area for scrolling (at least %1 × %2 pixels).")
             .arg(ScrollStitcher::minWidth).arg(ScrollStitcher::minHeight));
    return;
  }
  if (!ScrollStitcher::fits(pixels.width(), pixels.height())) {
    hint(tr("Select a smaller area for scrolling."));
    return;
  }
  QString error;
  if (!ScreenCaptureSource::checkPermission(&error)) {
    hint(error);
    return;
  }
  bool canOverlap = false;
#ifdef Q_OS_WIN
  canOverlap = ScreenCaptureSource::excludeWindows(winId(), 0);
#elif defined(Q_OS_MACOS)
  canOverlap = true;  // ScreenCaptureKit excludes the entire overlay.
#endif
  if (index >= 0) {
    if (!surfaces_[index].screen) return cancel();
    // Keep the full desktop available if the controls won't fit here.
    ScrollCapturePanel probe(surfaceWindow(index));
    if (!probe.place(localRect(index, selection_), canOverlap)) {
      hint(tr("Leave space above or below the selection for the controls."));
      return;
    }
    useSingleScreen(index);
  }
  ScreenRecordOptions options;
  options.showCursor = false;
  auto source = ScreenCaptureSource::create(targetScreen_, selection_, options, winId(), 0);
  source->setPixelCrop(pixels);
  beginScrolling(std::move(source), canOverlap);
}

void ScreenSelectionOverlay::beginScrolling(std::unique_ptr<ScreenCaptureSource> source,
                                            bool canOverlap) {
  auto* panel = new ScrollCapturePanel(this, sizeFormat_);
  if (!panel->place(selection_, canOverlap)) {
    delete panel;
    AppToolTip::showText(screenshotTools_,
                         tr("Leave space above or below the selection for the controls."),
                         AppToolTip::Placement::Above);
    return;
  }
  const QImage first = selectionPixels_.isEmpty() ? editor_.selection(selection_)
                                                  : editor_.image().copy(selectionPixels_);
  if (first.isNull()) {
    delete panel;
    return;
  }
  AppToolTip::hideText();
  delete picker_;
  picker_ = nullptr;
  scrollPanel_ = panel;
  editor_ = {};
  screenshotTools_->hide();
  sizeLabel_->hide();
  setCursor(Qt::ArrowCursor);
  // Keep fractional-DPI rounding outside the captured pixels.
  const auto outside = QRegion(rect()).subtracted(selection_.adjusted(-2, -2, 2, 2));
#ifdef Q_OS_MACOS
  if (QGuiApplication::platformName() == QStringLiteral("cocoa")) {
    scrollScreen_ = geometry();
    const auto origin = scrollScreen_.topLeft();
    setGeometry(panel->geometry().translated(origin));
    panel->move(0, 0);
    // AppKit can move small panels down below the menu bar. Only clip
    // that edge: availableGeometry() also excludes the Dock on three sides.
    auto bounds = targetScreen_->geometry();
    bounds.setTop(targetScreen_->availableGeometry().top());
    const auto strips = outside.translated(origin).intersected(bounds).subtracted(geometry());
    for (const auto& strip : strips) {
      auto* shade = new ScrollShade(this, strip, selection_.translated(origin));
      scrollShades_.append(shade);
      shade->show();
    }
  } else
#endif
  {
    setMask(outside.united(panel->geometry()));
  }
  connect(panel, &ScrollCapturePanel::cancelled, this, &ScreenSelectionOverlay::cancel);
  connect(panel, &ScrollCapturePanel::completed, this, &ScreenSelectionOverlay::reviewScroll);
  const auto stopIfActive = [this, panel] {
    if (scrollPanel_ == panel) cancel();
  };
  connect(targetScreen_, &QScreen::geometryChanged, panel, stopIfActive);
  connect(targetScreen_, &QObject::destroyed, panel, stopIfActive);
  setFocus();
  repaint();
  panel->start(std::move(source), first);
}

void ScreenSelectionOverlay::resetScrolling() {
  if (scrollPanel_) {
    scrollPanel_->stop();
    scrollPanel_->hide();
#ifdef Q_OS_MACOS
    if (!scrollScreen_.isEmpty()) {
      qDeleteAll(scrollShades_);
      scrollShades_.clear();
      setGeometry(scrollScreen_);
      scrollScreen_ = {};
    }
#endif
    scrollPanel_->deleteLater();
    scrollPanel_ = nullptr;
    clearMask();
  }
  delete reviewScroll_;
  reviewScroll_ = nullptr;
  reviewPan_ = nullptr;
}

void ScreenSelectionOverlay::reviewScroll(const QImage& image, Output output, bool incomplete) {
  resetScrolling();
  if (image.isNull()) {
    cancel();
    return;
  }
  // The complete image is the annotation canvas. Scrolling only changes
  // its origin on screen, so strokes and crops keep their image coordinates.
  reviewScroll_ = new QScrollBar(Qt::Vertical, this);
  reviewIncomplete_ = incomplete;
  reviewScroll_->setObjectName("scrollReviewBar");
  reviewScroll_->setFocusPolicy(Qt::NoFocus);
  reviewScroll_->setCursor(Qt::ArrowCursor);
  reviewPan_ = new QTimer(reviewScroll_);
  reviewPan_->setInterval(16);
  connect(reviewPan_, &QTimer::timeout, this, &ScreenSelectionOverlay::panReview);
  connect(reviewScroll_, &QScrollBar::valueChanged, this, [this] {
    finishText(true);
    update();
  });
  const int displayWidth = qMin(selection_.width(), reviewViewport().width());
  reviewSize_ = QSize(displayWidth, qMax(1, qRound(image.height() * qreal(displayWidth) / image.width())));
  editor_.reset(image, reviewSize_);
  selection_ = canvasRect();
  screenshotTools_->reset();
  screenshotTools_->setReview(true);
  setCursor(Qt::CrossCursor);
  updateSelection(canvasRect());
  // A gap may have occurred in the final frames, after the last preview.
  // Show exactly what can be saved before performing any output action.
  if (!incomplete && output != Output::Edit) finishScreenshot(output);
}

QRect ScreenSelectionOverlay::canvasRect() const {
  if (!surfaces_.isEmpty()) return desktop_.bounds();
  return reviewScroll_ ? QRect(QPoint(), reviewSize_) : rect();
}

QRect ScreenSelectionOverlay::reviewViewport() const {
  return rect().adjusted(24, 47, -24, width() < 800 ? -147 : -110);
}

QPoint ScreenSelectionOverlay::canvasOrigin() const {
  if (!reviewScroll_) return {};
  const auto view = reviewViewport();
  return {(width() - reviewSize_.width()) / 2,
          view.top() + qMax(0, (view.height() - reviewSize_.height()) / 2) - reviewScroll_->value()};
}

void ScreenSelectionOverlay::layoutReview() {
  const auto view = reviewViewport();
  reviewScroll_->setGeometry(width() - 19, view.top(), 13, view.height());
  reviewScroll_->setRange(0, qMax(0, reviewSize_.height() - view.height()));
  reviewScroll_->setPageStep(view.height());
  reviewScroll_->setSingleStep(48);
  reviewScroll_->setVisible(reviewScroll_->maximum() > 0);
  if (selection_.isEmpty()) return;
  const auto size = sizeFormat_.label(editor_.pixelRect(selection_).size());
  const auto text = reviewIncomplete_
      ? tr("Partial capture. Check before saving.   ·   %1   ·   Enter to save and copy")
      : tr("%1   ·   Scroll to review   ·   Drag to crop   ·   Ctrl+A for all");
  const QString hint = text.arg(size);
  sizeLabel_->setToolTip(hint);
  sizeLabel_->setText(sizeLabel_->fontMetrics().elidedText(hint, Qt::ElideRight, width() - 44));
  sizeLabel_->adjustSize();
  sizeLabel_->move((width() - sizeLabel_->width()) / 2, 8);
  sizeLabel_->show();
}

void ScreenSelectionOverlay::panReview() {
  // Keep the first corner anchored in the document as the user drags a
  // crop into the next screenful. The pointer can stay still at the edge.
  const auto view = reviewViewport();
  const int y = reviewPointer_.y();
  const int edge = qBound(0, view.height() / 4, 16);
  const int speed = y - qBound(view.top() + edge, y, qMax(view.top() + edge, view.bottom() - edge));
  const int previous = reviewScroll_->value();
  reviewScroll_->setValue(previous + qBound(-50, speed / 2, 50));
  if (previous == reviewScroll_->value()) {
    reviewPan_->stop();
    return;
  }
  const QPoint point = reviewPointer_ - canvasOrigin();
  updateSelection(selecting_ ? ScreenshotEditor::dragRect(origin_, point) : resizedSelection(point));
}

void ScreenSelectionOverlay::paintReview(QPainter& p) {
  p.fillRect(rect(), QColor("#101521"));
  p.save();
  p.setClipRect(reviewViewport());
  p.translate(canvasOrigin());
  p.drawImage(canvasRect(), editor_.image());
  if (drawing_) editor_.paintPreview(p, stroke_);
  if (!selection_.isEmpty() && selection_ != canvasRect()) {
    p.save();
    p.setClipRegion(QRegion(canvasRect()).subtracted(selection_), Qt::IntersectClip);
    p.fillRect(canvasRect(), QColor(5, 9, 20, 135));
    p.restore();
    p.setPen(QPen(QColor("#658aff"), 3));
    p.drawRect(selection_);
  }
  if (screenshotTools_->tool() == ScreenshotEditor::Select && !selection_.isEmpty()) {
    p.setPen(QPen(QColor("#6484ff"), 2));
    p.setBrush(Qt::white);
    const auto center = selection_.center();
    for (int y : {selection_.top(), selection_.bottom()})
      p.drawRoundedRect(QRect(center.x() - 13, y - 3, 26, 6), 3, 3);
    const int y = (reviewViewport().translated(-canvasOrigin()) & selection_).center().y();
    if (y > selection_.top() + 20 && y < selection_.bottom() - 20) {
      for (int x : {selection_.left(), selection_.right()})
        p.drawRoundedRect(QRect(x - 3, y - 13, 6, 26), 3, 3);
    }
  }
  p.restore();
}
