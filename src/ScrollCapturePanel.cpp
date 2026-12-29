#include "ScrollCapturePanel.h"

#include "AppToolTip.h"
#include "ScreenCaptureSource.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QTimer>

class ScrollPreview final : public QPushButton {
 public:
  explicit ScrollPreview(QWidget* parent) : QPushButton(parent) {}

  void present(const ScrollCapture::Progress& progress, int height) {
    const bool lost = progress.state == ScrollCapture::State::Lost;
    if (progress.preview.cacheKey() == image_.cacheKey() && progress.position == position_ &&
        progress.size.height() == total_ && lost == lost_)
      return;
    image_ = progress.preview;
    total_ = progress.size.height();
    position_ = progress.position;
    height_ = height;
    lost_ = lost;
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(underMouse() ? QColor("#8197ff") : QColor("#374359"));
    p.setBrush(QColor("#111622"));
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 6, 6);
    if (image_.isNull() || total_ <= 0) return;
    const QSize fit =
        image_.size().scaled(size() - QSize(12, 12), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    QRect content(QPoint(), fit);
    content.moveCenter(rect().center());
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(content, image_);
    const qreal factor = qreal(fit.height()) / total_;
    const QRectF visible(content.x() - 1, content.y() + position_ * factor - 1, fit.width() + 2,
                         height_ * factor + 2);
    p.setPen(QPen(lost_ ? QColor("#ffca76") : QColor("#45e0af"), 2,
                  lost_ ? Qt::DashLine : Qt::SolidLine));
    p.setBrush(lost_ ? QColor(255, 202, 118, 30) : QColor(44, 208, 157, 24));
    p.drawRect(visible);
  }

 private:
  QImage image_;
  int position_ = 0, height_ = 0, total_ = 0;
  bool lost_ = false;
};

ScrollCapturePanel::ScrollCapturePanel(QWidget* parent, ScreenshotSizeFormat sizeFormat)
    : QWidget(parent), sizeFormat_(sizeFormat) {
  setObjectName("scrollCapturePanel");
  // A separate tooltip window could be included in the stitched image.
  AppToolTip::embedIn(this);
  setAttribute(Qt::WA_StyledBackground);
  setAttribute(Qt::WA_NoMousePropagation);
  setCursor(Qt::ArrowCursor);
  title_ = new QLabel(tr("Scrolling screenshot"), this);
  title_->setObjectName("scrollTitle");
  dimensions_ = new QLabel(this);
  dimensions_->setObjectName("scrollSize");
  message_ = new QLabel(this);
  message_->setObjectName("scrollMessage");
  message_->setWordWrap(true);
  preview_ = new ScrollPreview(this);
  preview_->setObjectName("scrollPreview");
  preview_->setAccessibleName(tr("Review and annotate"));
  preview_->setToolTip(preview_->accessibleName());
  connect(preview_, &QPushButton::clicked, this, [this] { request(ScreenshotOutput::Edit); });

  const auto button = [this](const char* name, const char* icon, const QString& label) {
    auto* b = new QPushButton(this);
    b->setObjectName(name);
    b->setIcon(QIcon(QStringLiteral(":/player-icons/%1.svg").arg(icon)));
    b->setIconSize({19, 19});
    b->setAccessibleName(label);
    b->setToolTip(label);
    return b;
  };
  close_ = button("scrollClose", "screenshot-close", tr("Cancel (Esc)"));
  connect(close_, &QPushButton::clicked, this, &ScrollCapturePanel::cancelled);
  automatic_ = button("scrollAuto", "play", tr("Auto scroll (A)"));
  automatic_->setCheckable(true);
  connect(automatic_, &QPushButton::toggled, this, [this](bool on) {
    autoClock_.invalidate();
    target_ = 0;
    pacer_ = {};
    if (on) autoStop_ = AutoStop::None;
    automatic_->setIcon(QIcon(on ? ":/player-icons/pause.svg" : ":/player-icons/play.svg"));
    automatic_->setAccessibleName(on ? tr("Stop scrolling (A)") : tr("Auto scroll (A)"));
    automatic_->setToolTip(automatic_->accessibleName());
    if (!automatic_->text().isEmpty())
      automatic_->setText(on ? tr("Stop scrolling") : tr("Auto scroll"));
  });
  using Edit = ScrollCapture::Edit;
  const auto trimButton = [&](const char* id, const char* icon, const QString& name, Edit action) {
    auto* b = button(id, icon, name);
    b->setEnabled(false);
    connect(b, &QPushButton::clicked, this, [this, action] { edit(action); });
    return b;
  };
  trimAbove_ = trimButton("scrollTrimAbove", "shot-trim-above", tr("Trim above this view (J)"),
                          Edit::TrimAbove);
  trimBelow_ = trimButton("scrollTrimBelow", "shot-trim-below", tr("Trim below this view (K)"),
                          Edit::TrimBelow);
  undoTrim_ = trimButton(
      "scrollUndoTrim", "shot-undo",
      tr("Undo trim (%1)").arg(QKeySequence(QKeySequence::Undo).toString(QKeySequence::NativeText)),
      Edit::Undo);
  const auto action = [&](const char* name, const char* icon, const QString& label,
                          ScreenshotOutput output) {
    auto* b = button(name, icon, label);
    connect(b, &QPushButton::clicked, this, [this, output] { request(output); });
    actions_ << b;
  };
  action("scrollEdit", "shot-pen", tr("Review and annotate"), ScreenshotOutput::Edit);
  action("scrollOcr", "ocr", tr("Extract text (E)"), ScreenshotOutput::Ocr);
  action("scrollPin", "shot-pin", tr("Pin to screen"), ScreenshotOutput::Pin);
  action("scrollSave", "download", tr("Save as…"), ScreenshotOutput::SaveAs);
  copy_ = button("scrollCopy", "screenshot-copy", tr("Save and copy (Enter)"));
  connect(copy_, &QPushButton::clicked, this, [this] { request(ScreenshotOutput::Copy); });
  for (auto* b : findChildren<QPushButton*>()) {
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);
  }
  timer_ = new QTimer(this);
  timer_->setInterval(50);
  connect(timer_, &QTimer::timeout, this, &ScrollCapturePanel::refresh);
}

ScrollCapturePanel::~ScrollCapturePanel() {
  stop();
}

bool ScrollCapturePanel::place(QRect selection, bool canOverlap) {
  globalArea_ = QRect(parentWidget()->mapToGlobal(selection.topLeft()), selection.size());
  const QSize canvas = parentWidget()->size();
  const int side = 202;
  const int margin = 12;
  const bool right = canvas.width() - selection.right() - 1 >= side + 2 * margin;
  if (canvas.height() >= 380 && (right || selection.left() >= side + 2 * margin)) {
    const int h = qBound(356, selection.height(), qMin(640, canvas.height() - 2 * margin));
    const int x = right ? selection.right() + 1 + margin : selection.left() - margin - side;
    const int y = qBound(margin, selection.top(), canvas.height() - h - margin);
    setGeometry(x, y, side, h);
    title_->setGeometry(13, 6, width() - 50, 30);
    close_->setGeometry(width() - 38, 5, 30, 30);
    const int controlsY = h - 183;
    preview_->setGeometry(12, 42, width() - 24, controlsY - 46);
    dimensions_->setGeometry(8, controlsY, width() - 16, 22);
    dimensions_->setAlignment(Qt::AlignCenter);
    message_->setGeometry(10, controlsY + 21, width() - 20, 37);
    message_->setAlignment(Qt::AlignCenter);
    trimAbove_->setIcon({});
    trimBelow_->setIcon({});
    trimAbove_->setText(tr("Cut top"));
    trimBelow_->setText(tr("Cut end"));
    trimAbove_->setGeometry(12, controlsY + 61, 71, 30);
    trimBelow_->setGeometry(85, controlsY + 61, 71, 30);
    undoTrim_->setGeometry(158, controlsY + 61, 32, 30);
    automatic_->setGeometry(12, controlsY + 97, width() - 24, 34);
    automatic_->setText(tr("Auto scroll"));
    for (int i = 0; i < actions_.size(); ++i) actions_[i]->setGeometry(12 + i * 36, h - 46, 34, 34);
    copy_->setGeometry(width() - 46, h - 46, 34, 34);
  } else {
    const int w = qMin(708, canvas.width() - 16);
    const int h = 74;
    if (w < 356 || canvas.height() < h + 16) return false;
    const int x = qBound(8, selection.center().x() - w / 2, canvas.width() - 8 - w);
    int y = selection.bottom() + margin;
    if (y + h > canvas.height() - 8) y = selection.top() - margin - h;
    if (y < 8) {
      if (!canOverlap) return false;
      y = canvas.height() - h - margin;
    }
    setGeometry(x, y, w, h);
    title_->hide();
    preview_->setGeometry(9, 9, 46, 56);
    const int buttonWidth = w >= 450 ? 36 : (w >= 390 ? 32 : 28);
    const int copyWidth = 36;
    const int autoWidth = w >= 600 ? 132 : buttonWidth;
    const int actionsWidth = autoWidth + 3 * buttonWidth;
    const int first = w - 18 - copyWidth - buttonWidth - actionsWidth;
    dimensions_->setGeometry(65, 6, first - 65, 22);
    message_->setGeometry(65, 26, first - 68, 42);
    if (autoWidth > buttonWidth) automatic_->setText(tr("Auto scroll"));
    automatic_->setGeometry(first, 4, autoWidth, 32);
    trimAbove_->setGeometry(first + autoWidth, 4, buttonWidth, 32);
    trimBelow_->setGeometry(first + autoWidth + buttonWidth, 4, buttonWidth, 32);
    undoTrim_->setGeometry(first + autoWidth + 2 * buttonWidth, 4, buttonWidth, 32);
    for (int i = 0; i < actions_.size(); ++i)
      actions_[i]->setGeometry(first + i * actionsWidth / 4, 38, actionsWidth / 4, 32);
    copy_->setGeometry(w - 12 - buttonWidth - copyWidth, 19, copyWidth, 36);
    close_->setGeometry(w - 8 - buttonWidth, 20, buttonWidth, 34);
  }
  return true;
}

void ScrollCapturePanel::start(std::unique_ptr<ScreenCaptureSource> source, QImage first) {
  initialHeight_ = first.height();
  capture_ = new ScrollCapture(std::move(source), std::move(first));
  capture_->setParent(this);
  connect(capture_, &QThread::finished, this, &ScrollCapturePanel::deliver);
  status(tr("Preparing…"));
  show();
  raise();
  timer_->start();
  capture_->start();
}

void ScrollCapturePanel::stop() {
  timer_->stop();
  if (!capture_) return;
  disconnect(capture_, nullptr, this, nullptr);
  capture_->requestInterruption();
  // Do not block Esc on display enumeration or asynchronous platform shutdown.
  if (qApp && !QCoreApplication::closingDown()) capture_->setParent(qApp);
  connect(capture_, &QThread::finished, capture_, &QObject::deleteLater);
  if (capture_->isFinished()) capture_->deleteLater();
  capture_ = nullptr;
}

void ScrollCapturePanel::status(const QString& text, bool warning, const QString& shortText) {
  if (message_->accessibleName() == text) return;
  message_->setAccessibleName(text);
  const bool compact = message_->width() < 165 && !shortText.isEmpty();
  message_->setToolTip(compact ? text : QString());
  message_->setText(compact ? shortText : text);
  message_->setStyleSheet(warning ? "color: #ffca76;" : "color: #c4cfe5;");
}

void ScrollCapturePanel::stepAutoScroll(const ScrollCapture::Progress& progress) {
  lastMove_ = progress.moves;
#ifdef Q_OS_MACOS
  if (!autoClock_.isValid() && !macAutoScrollAllowed()) {
    autoStop_ = AutoStop::Permission;
    automatic_->setChecked(false);
    return;
  }
#endif
  const QPoint cursor = QCursor::pos();
  if (!globalArea_.contains(cursor) || rect().contains(mapFromGlobal(cursor))) {
    if (autoClock_.isValid())
      automatic_->setChecked(false);
    else
      status(tr("Move the pointer inside"), false, tr("Point inside"));
    return;
  }
  if (QGuiApplication::queryKeyboardModifiers() != Qt::NoModifier ||
      QApplication::mouseButtons() != Qt::NoButton || !isActiveWindow()) {
    automatic_->setChecked(false);
    return;
  }
  if (!autoClock_.isValid()) autoClock_.start();
  const auto now = autoClock_.elapsed();
  using Action = ScrollPacer::Action;
  const auto action = pacer_.advance(now, progress.travel, progress.direction,
                                     progress.movingHeight, progress.pending);
  if (action == Action::Wait) {
    if (progress.pending || pacer_.waiting(now))
      status(tr("Waiting for page…"), false, tr("Waiting…"));
    else
      status(progress.direction > 0 ? tr("Scrolling down") : tr("Scrolling up"));
    return;
  }
  if (action != Action::Send || !scrollUnderPointer(progress.direction, target_, pacer_.units())) {
    if (action == Action::Stopped)
      autoStop_ = AutoStop::Idle;
    else if (action == Action::TooLarge)
      autoStop_ = AutoStop::LargeStep;
    else if (action == Action::Unstable)
      autoStop_ = AutoStop::Changing;
    else
      autoStop_ = AutoStop::Manual;
    automatic_->setChecked(false);
    return;
  }
  if (!pacer_.waiting(now))
    status(progress.direction > 0 ? tr("Scrolling down") : tr("Scrolling up"));
}

void ScrollCapturePanel::refresh() {
  if (!capture_ || finishing_) return;
  const auto progress = capture_->progress();
  if (progress.size.isEmpty()) return;
  preview_->present(progress, initialHeight_);
  auto size = sizeFormat_.label(progress.size);
  dimensions_->setToolTip(size);
  if (dimensions_->fontMetrics().horizontalAdvance(size) > dimensions_->width())
    size.remove(' ');
  dimensions_->setText(size);
  using State = ScrollCapture::State;
  if (progress.state == State::Starting) return;
  const bool tracking = progress.state == State::Tracking;
  if (!tracking) automatic_->setChecked(false);
  automatic_->setEnabled(tracking);
  trimAbove_->setEnabled(tracking && progress.position > 0);
  trimBelow_->setEnabled(tracking && progress.position + initialHeight_ < progress.size.height());
  undoTrim_->setEnabled(tracking && progress.canUndo);
  if (lastMove_ != progress.moves || !tracking) autoStop_ = AutoStop::None;
  if (progress.state == State::Lost) {
    status(tr("Scroll back to the amber frame"), true, tr("Scroll back"));
  } else if (progress.state == State::Limit) {
    status(tr("Size limit reached. Finish to keep this image."), true, tr("Size limit"));
  } else if (progress.state == State::Failed) {
    status(tr("Capture stopped. Check the preview."), true, tr("Check preview"));
    message_->setToolTip(progress.error);
  } else if (automatic_->isChecked()) {
    stepAutoScroll(progress);
  } else if (autoStop_ == AutoStop::Permission) {
    status(tr("Allow Accessibility in System Settings"), true, tr("Allow Accessibility"));
  } else if (autoStop_ == AutoStop::LargeStep) {
    status(tr("Enlarge selection or scroll slowly"), true, tr("Scroll slowly"));
  } else if (autoStop_ == AutoStop::Changing) {
    status(tr("Page keeps changing. Scroll manually"), true, tr("Scroll slowly"));
  } else if (autoStop_ == AutoStop::Manual) {
    status(tr("Scroll manually here"), true, tr("Scroll slowly"));
  } else if (progress.pending) {
    status(tr("Waiting for page…"), false, tr("Waiting…"));
  } else if (progress.obstructed) {
    status(tr("Floating control at edge. Check preview"), true, tr("Check edges"));
  } else if (progress.trimmed) {
    status(tr("Aligned edges. Trimmed %1 px").arg(progress.trimmed), false,
           tr("Trimmed %1 px").arg(progress.trimmed));
  } else if (autoStop_ == AutoStop::Idle) {
    status(tr("No more movement"), false, tr("Stopped"));
  } else if (progress.recovered) {
    status(tr("Back on track. Keep scrolling"), false, tr("Keep scrolling"));
  } else {
    status(progress.moves ? tr("Scroll or press Enter to finish")
                          : tr("Scroll up or down inside the selection"),
           false, progress.moves ? tr("Enter to finish") : tr("Scroll inside"));
  }
}

void ScrollCapturePanel::edit(ScrollCapture::Edit action) {
  if (!capture_ || finishing_) return;
  automatic_->setChecked(false);
  autoStop_ = AutoStop::None;
  capture_->edit(action);
}

void ScrollCapturePanel::request(ScreenshotOutput output) {
  if (finishing_ || !capture_) return;
  automatic_->setChecked(false);
  finishing_ = true;
  output_ = output;
  timer_->stop();
  status(tr("Finishing…"));
  setEnabled(false);
  capture_->finish();
  if (capture_->isFinished()) deliver();
}

void ScrollCapturePanel::deliver() {
  if (!capture_) return;
  if (capture_->result().isNull()) {
    stop();
    setEnabled(true);
    status(tr("Capture failed. Press Esc to cancel."), true, tr("Press Esc"));
    automatic_->setEnabled(false);
    trimAbove_->setEnabled(false);
    trimBelow_->setEnabled(false);
    undoTrim_->setEnabled(false);
    preview_->setEnabled(false);
    copy_->setEnabled(false);
    for (auto* action : actions_) action->setEnabled(false);
    return;
  }
  if (!finishing_) {
    refresh();
    timer_->stop();
    return;
  }
  const QImage result = capture_->result();
  const bool incomplete = capture_->progress().state != ScrollCapture::State::Tracking;
  stop();
  emit completed(result, output_, incomplete);
}

void ScrollCapturePanel::key(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) emit cancelled();
  // Queue directly so a quick J and Ctrl+Z works between preview updates.
  else if (event->matches(QKeySequence::Undo) && !event->isAutoRepeat())
    edit(ScrollCapture::Edit::Undo);
  else if (event->matches(QKeySequence::Save))
    request(ScreenshotOutput::SaveAs);
  else if (event->matches(QKeySequence::Copy) || event->key() == Qt::Key_Return ||
           event->key() == Qt::Key_Enter)
    request(ScreenshotOutput::Copy);
  else if (event->key() == Qt::Key_T && event->modifiers() == Qt::ControlModifier)
    request(ScreenshotOutput::Pin);
  else if (event->modifiers() == Qt::NoModifier) {
    if (event->key() == Qt::Key_E) request(ScreenshotOutput::Ocr);
    if (event->key() == Qt::Key_A && !event->isAutoRepeat()) automatic_->click();
    if (event->key() == Qt::Key_J && !event->isAutoRepeat()) edit(ScrollCapture::Edit::TrimAbove);
    if (event->key() == Qt::Key_K && !event->isAutoRepeat()) edit(ScrollCapture::Edit::TrimBelow);
  }
}
