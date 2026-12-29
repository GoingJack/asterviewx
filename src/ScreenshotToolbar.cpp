#include "ScreenshotToolbar.h"

#include <QBoxLayout>
#include <QButtonGroup>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>

namespace {
using Editor = ScreenshotEditor;
struct ToolInfo {
  Editor::Tool tool;
  const char* icon;
  const char* name;
  int key;
};
const ToolInfo tools[] = {
    {Editor::Select, "shot-select", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Select"), Qt::Key_V},
    {Editor::Rectangle, "shot-rect", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Rectangle"), Qt::Key_R},
    {Editor::Ellipse, "shot-oval", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Ellipse"), Qt::Key_O},
    {Editor::Line, "shot-line", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Line"), Qt::Key_L},
    {Editor::Arrow, "shot-arrow", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Arrow"), Qt::Key_A},
    {Editor::Pen, "shot-pen", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Pen"), Qt::Key_P},
    {Editor::Highlighter, "shot-highlight", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Highlighter"), Qt::Key_H},
    {Editor::Mosaic, "shot-mosaic", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Mosaic"), Qt::Key_M},
    {Editor::Text, "shot-text", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Text"), Qt::Key_T},
    {Editor::Number, "shot-number", QT_TRANSLATE_NOOP("ScreenshotToolbar", "Number"), Qt::Key_N},
};

QHBoxLayout* strip(QWidget* parent, int spacing = 2) {
  auto* layout = new QHBoxLayout(parent);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(spacing);
  return layout;
}

QFrame* separator(QWidget* parent) {
  auto* line = new QFrame(parent);
  line->setObjectName("shotDivider");
  line->setFixedSize(1, 18);
  return line;
}

QPushButton* iconButton(QWidget* parent, const char* icon, const QString& name,
                        const QString& keys) {
  auto* button = new QPushButton(parent);
  button->setObjectName(icon);
  button->setAccessibleName(name);
  button->setToolTip(name + " (" + keys + ")");
  button->setIcon(QIcon(QStringLiteral(":/player-icons/%1.svg").arg(icon)));
  button->setIconSize(QSize(20, 20));
  button->setFixedSize(32, 32);
  return button;
}

class ColorButton final : public QPushButton {
 public:
  ColorButton(QColor color, QWidget* parent) : QPushButton(parent), color_(color) {
    setFixedSize(22, 26);
    setAccessibleName(color_.name());
    setToolTip(color_.name().toUpper());
    setCheckable(true);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color_);
    const auto center = QRectF(rect()).center();
    const int radius = underMouse() ? 8 : 7;
    painter.drawEllipse(center, radius, radius);
    if (isChecked()) {
      painter.setBrush(Qt::NoBrush);
      painter.setPen(QPen(QColor("#f4f6ff"), 1.4));
      painter.drawEllipse(center, 9.6, 9.6);
    }
  }

 private:
  QColor color_;
};

const QColor swatches[] = {QColor("#ff5148"), QColor("#ff983f"), QColor("#ffda42"),
                           QColor("#3bdb91"), QColor("#3ba7ff"), QColor("#a989ff"),
                           QColor(Qt::white), QColor("#0b0e15")};
}  // namespace

ScreenshotToolbar::ScreenshotToolbar(QWidget* parent) : QWidget(parent) {
  setObjectName("screenshotToolbar");
  setAttribute(Qt::WA_StyledBackground);
  setAttribute(Qt::WA_NoMousePropagation);
  setCursor(Qt::ArrowCursor);
  stack_ = new QVBoxLayout(this);
  stack_->setContentsMargins(7, 6, 7, 6);
  stack_->setSpacing(5);
  row_ = new QBoxLayout(QBoxLayout::LeftToRight);
  row_->setSpacing(7);
  stack_->addLayout(row_);
  drawing_ = new QWidget(this);
  auto* drawRow = strip(drawing_);
  grip_ = new QWidget(drawing_);
  grip_->setObjectName("shotGrip");
  grip_->setFixedSize(13, 32);
  grip_->setToolTip(tr("Drag to move the toolbar"));
  grip_->setCursor(Qt::OpenHandCursor);
  grip_->installEventFilter(this);
  drawRow->addWidget(grip_);
  tools_ = new QButtonGroup(this);
  for (const auto& info : tools) {
    auto* button = iconButton(drawing_, info.icon, tr(info.name), QKeySequence(info.key).toString());
    button->setCheckable(true);
    tools_->addButton(button, info.tool);
    drawRow->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, tool = info.tool] {
      selectTool(tool == tool_ ? Editor::Select : tool);
    });
  }
  row_->addWidget(drawing_, 0, Qt::AlignCenter);
  divider_ = separator(this);
  row_->addWidget(divider_, 0, Qt::AlignVCenter);
  actions_ = new QWidget(this);
  auto* actions = strip(actions_);
  const auto action = [&](const char* icon, const QString& label, const QString& keys,
                          void (ScreenshotToolbar::*signal)()) {
    auto* button = iconButton(actions_, icon, label, keys);
    actions->addWidget(button);
    connect(button, &QPushButton::clicked, this, signal);
    return button;
  };
  undo_ = action("shot-undo", tr("Undo"), "Ctrl+Z", &ScreenshotToolbar::undoRequested);
  redo_ = action("shot-redo", tr("Redo"), "Ctrl+Shift+Z", &ScreenshotToolbar::redoRequested);
  for (auto* button : {undo_, redo_}) {
    auto* opacity = new QGraphicsOpacityEffect(button);
    opacity->setOpacity(0.36);
    button->setGraphicsEffect(opacity);
  }
  actions->addSpacing(5);
  actions->addWidget(separator(actions_), 0, Qt::AlignVCenter);
  actions->addSpacing(5);
  scroll_ = action("shot-scroll", tr("Scrolling screenshot"), "S", &ScreenshotToolbar::scrollRequested);
  action("ocr", tr("Extract text (OCR)"), "E", &ScreenshotToolbar::ocrRequested);
  action("shot-pin", tr("Pin to screen"), "Ctrl+T", &ScreenshotToolbar::pinRequested);
  action("download", tr("Save as…"), "Ctrl+S", &ScreenshotToolbar::saveAsRequested);
  action("screenshot-close", tr("Cancel"), "Esc", &ScreenshotToolbar::cancelRequested);
  auto* done = action("screenshot-copy", tr("Save and copy"), "Enter / Ctrl+C",
                      &ScreenshotToolbar::copyRequested);
  done->setObjectName("captureAction");
  row_->addWidget(actions_, 0, Qt::AlignCenter);

  options_ = new QWidget(this);
  options_->setObjectName("shotOptions");
  auto* options = strip(options_, 6);
  options->setContentsMargins(5, 3, 5, 3);
  title_ = new QLabel(options_);
  title_->setObjectName("shotToolName");
  options->addWidget(title_);
  palette_ = new QWidget(options_);
  auto* palette = strip(palette_);
  colors_ = new QButtonGroup(this);
  for (const auto& color : swatches) {
    auto* button = new ColorButton(color, palette_);
    colors_->addButton(button, colors_->buttons().size());
    palette->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, color] {
      styles_[tool_].color = color;
      emit styleChanged();
    });
  }
  options->addWidget(palette_);
  masks_ = new QWidget(options_);
  auto* effects = strip(masks_);
  effects_ = new QButtonGroup(this);
  const QStringList names{tr("Pixelate"), tr("Blur"), tr("Cover")};
  for (int i = 0; i < names.size(); ++i) {
    auto* button = new QPushButton(names.at(i), masks_);
    button->setObjectName(QString("mask%1").arg(i));
    button->setCheckable(true);
    effects_->addButton(button, i);
    effects->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, i] {
      styles_[Editor::Mosaic].mask = static_cast<Editor::Mask>(i);
      refreshOptions();
      emit styleChanged();
    });
  }
  options->addWidget(masks_);
  options->addStretch();
  sizes_ = new QWidget(options_);
  auto* sizes = strip(sizes_);
  weights_ = new QButtonGroup(this);
  const QStringList sizesText{tr("Small"), tr("Medium"), tr("Large")};
  for (int i = 0; i < sizesText.size(); ++i) {
    auto* button = new QPushButton(sizesText.at(i), sizes_);
    button->setObjectName(QString("size%1").arg(i));
    button->setAccessibleName(sizesText.at(i));
    button->setToolTip(sizesText.at(i) + " · " + tr("Adjust size with the mouse wheel or [ and ]"));
    button->setCheckable(true);
    weights_->addButton(button, i);
    sizes->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, i] { setSize(i); });
  }
  options->addWidget(sizes_);
  fill_ = new QPushButton(tr("Fill"), options_);
  fill_->setObjectName("shotFill");
  fill_->setCheckable(true);
  options->addWidget(fill_);
  connect(fill_, &QPushButton::clicked, this, [this](bool filled) {
    styles_[tool_].filled = filled;
    emit styleChanged();
  });
  stack_->addWidget(options_);
  for (auto* button : findChildren<QPushButton*>()) {
    button->setFocusPolicy(Qt::NoFocus);
    button->setCursor(Qt::PointingHandCursor);
  }
  reset();
  hide();
}

void ScreenshotToolbar::reset() {
  setReview(false);
  styles_.fill(Editor::Style{});
  styles_[Editor::Highlighter].color = swatches[2];
  setHistory(false, false);
  selectTool(Editor::Select);
}

void ScreenshotToolbar::setReview(bool review) {
  review_ = review;
  scroll_->setVisible(!review);
  resetPosition();
}

void ScreenshotToolbar::setHistory(bool canUndo, bool canRedo) {
  undo_->setEnabled(canUndo);
  redo_->setEnabled(canRedo);
  undo_->graphicsEffect()->setEnabled(!canUndo);
  redo_->graphicsEffect()->setEnabled(!canRedo);
}

void ScreenshotToolbar::selectTool(Tool tool) {
  tool_ = tool;
  tools_->button(tool)->setChecked(true);
  refreshOptions();
  emit toolChanged();
}

bool ScreenshotToolbar::handleToolKey(int key) {
  for (const auto& info : tools) {
    if (key != info.key) continue;
    selectTool(info.tool);
    return true;
  }
  return false;
}

void ScreenshotToolbar::setSize(int size) {
  styles_[tool_].size = qBound(0, size, 2);
  weights_->button(styleForTool().size)->setChecked(true);
  emit styleChanged();
}

void ScreenshotToolbar::changeSize(int delta) {
  if (tool_ != Editor::Select && sizes_->isVisible()) setSize(styleForTool().size + delta);
}

void ScreenshotToolbar::refreshOptions() {
  if (tool_ == Editor::Select) {
    options_->hide();
    return;
  }
  const auto& style = styleForTool();
  const bool shape = tool_ == Editor::Rectangle || tool_ == Editor::Ellipse;
  const bool mosaic = tool_ == Editor::Mosaic;
  title_->setText(tools_->button(tool_)->accessibleName());
  masks_->setVisible(mosaic);
  palette_->setVisible(!mosaic);
  fill_->setVisible(shape);
  fill_->setChecked(style.filled);
  sizes_->setVisible(!(mosaic && style.mask == Editor::Cover));
  weights_->button(style.size)->setChecked(true);
  effects_->button(style.mask)->setChecked(true);
  for (auto* button : colors_->buttons())
    if (swatches[colors_->id(button)] == style.color) button->setChecked(true);
  // Establish the visible option groups before the parent measures the row.
  options_->show();
  options_->layout()->activate();
  options_->updateGeometry();
}

bool ScreenshotToolbar::compactLayout(int width) const {
  return drawing_->sizeHint().width() + actions_->sizeHint().width() + 50 > width;
}

bool ScreenshotToolbar::fitsOutside(const QRect& selection, const QRect& bounds) const {
  // Measure without moving the widget between native windows. The target
  // screen can require a different number of rows than the current one.
  const auto margins = stack_->contentsMargins();
  const int tools = drawing_->sizeHint().height(), actions = actions_->sizeHint().height();
  const int rows = compactLayout(bounds.width()) ? tools + row_->spacing() + actions : qMax(tools, actions);
  const int extra = options_->isHidden() ? 0 : stack_->spacing() + options_->sizeHint().height();
  const int height = margins.top() + rows + extra + margins.bottom();
  return selection.top() - height - 12 >= bounds.top() + 8 ||
         selection.bottom() + 12 + height + 8 <= bounds.bottom() + 1;
}

void ScreenshotToolbar::place(const QRect& selection) {
  if (selection.isEmpty()) {
    resetPosition();
    hide();
    return;
  }
  const QSize canvas = parentWidget()->size();
  ensurePolished();
  const bool compact = compactLayout(canvas.width());
  row_->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  divider_->setVisible(!compact);
  title_->setVisible(!compact);
  for (auto* button : weights_->buttons()) {
    const auto label = button->accessibleName();
    button->setText(compact ? label.left(1) : label);
  }
  sizes_->layout()->activate();
  options_->layout()->activate();
  stack_->activate();
  resize(sizeHint());
  if (!userGrip_.isNull()) {
    placeGrip(userGrip_);
  } else if (review_) {
    stack_->setDirection(QBoxLayout::TopToBottom);
    moveInsideCanvas(QPoint((canvas.width() - width()) / 2, canvas.height() - height() - 12));
  } else {
    const int x = selection.right() - width() + 1;
    const int below = selection.bottom() + 12;
    const int above = selection.top() - height() - 12;
    const bool flip = below + height() + 8 > canvas.height() &&
                      above >= parentWidget()->contentsRect().top() + 8;
    // Keep the primary row closest to the selection when options open above it.
    stack_->setDirection(flip ? QBoxLayout::BottomToTop : QBoxLayout::TopToBottom);
    moveInsideCanvas(QPoint(x, flip ? above : below));
  }
  // Flipping the rows normally queues a layout pass. Finish it now so
  // the next press sees the new grip and button positions immediately.
  stack_->activate();
  show();
  raise();
}

void ScreenshotToolbar::moveInsideCanvas(QPoint position) {
  const auto bounds = parentWidget()->contentsRect().adjusted(8, 8, -8, -8);
  move(qBound(bounds.left(), position.x(), qMax(bounds.left(), bounds.right() + 1 - width())),
       qBound(bounds.top(), position.y(), qMax(bounds.top(), bounds.bottom() + 1 - height())));
}

void ScreenshotToolbar::placeGrip(QPoint anchor) {
  // The options row can flip sides or the buttons can wrap on a narrow
  // display. Anchor the grip itself, independent of the toolbar's top edge.
  const int top = anchor.y() - stack_->contentsMargins().top();
  const bool flip = top + height() + 8 > parentWidget()->height();
  stack_->setDirection(flip ? QBoxLayout::BottomToTop : QBoxLayout::TopToBottom);
  stack_->activate();
  moveInsideCanvas(anchor - grip_->mapTo(this, QPoint()));
  userGrip_ = grip_->mapTo(parentWidget(), QPoint());
}

void ScreenshotToolbar::dragTo(QPoint pointer) {
  placeGrip(pointer - dragOffset_);
}

bool ScreenshotToolbar::eventFilter(QObject* watched, QEvent* event) {
  if (watched != grip_) return QWidget::eventFilter(watched, event);
  if (event->type() == QEvent::Paint) {
    QPainter painter(grip_);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(QColor(grip_->underMouse() ? "#edf2ff" : "#919db9"));
    painter.setPen(Qt::NoPen);
    for (int y : {11, 16, 21})
      for (int x : {4, 9}) painter.drawEllipse(QPointF(x, y), 1.3, 1.3);
    return true;
  }
  if (event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton) {
      dragOffset_ = mouse->pos();
      grip_->setCursor(Qt::ClosedHandCursor);
    }
    return true;
  }
  if (event->type() == QEvent::MouseMove) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->buttons().testFlag(Qt::LeftButton)) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      emit dragRequested(mouse->globalPosition().toPoint());
#else
      emit dragRequested(mouse->globalPos());
#endif
    }
    return true;
  }
  if (event->type() == QEvent::MouseButtonRelease) {
    grip_->setCursor(Qt::OpenHandCursor);
    return true;
  }
  return QWidget::eventFilter(watched, event);
}
