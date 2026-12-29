#include "AppToolTip.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QHeaderView>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScreen>
#include <QTextLayout>
#include <QTimer>
#include <QtMath>

namespace AppToolTip {
namespace {
constexpr int paddingX = 12;
constexpr int paddingY = 7;
constexpr int arrow = 4;
constexpr int radius = 7;
constexpr int gap = 8;
constexpr int margin = 6;
constexpr auto embedded = "embedToolTips";
const auto popupFlags = Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint |
                        Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput;

class Bubble final : public QWidget {
 public:
  Bubble(QWidget* owner, const QRect& area, const QString& text, Placement placement, QWidget* panel)
      : QWidget(panel ? panel : owner, panel ? Qt::WindowFlags() : popupFlags),
        owner_(owner), area_(area) {
    setObjectName("appToolTip");
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_QuitOnClose, false);
    setAccessibleName(text);
    ensurePolished();
    // Use the stylesheet palette, but paint the body and arrow as one silhouette.
    setAttribute(Qt::WA_StyledBackground, false);

    QRect target(area);
    QRect bounds;
    if (panel) {
      connect(owner, &QObject::destroyed, this, &QWidget::close);
      target.moveTopLeft(owner->mapTo(panel, area.topLeft()));
      bounds = panel->contentsRect().adjusted(margin, margin, -margin, -margin);
    } else {
      target.moveTopLeft(owner->mapToGlobal(area.topLeft()));
      auto* screen = QGuiApplication::screenAt(target.center());
      if (!screen) screen = QGuiApplication::primaryScreen();
      bounds = screen->availableGeometry().adjusted(margin, margin, -margin, -margin);
    }
    place(target, bounds, text, placement);
    setAttribute(Qt::WA_DeleteOnClose);
    // Like Qt, allow more reading time for long previews.
    const int duration = owner->toolTipDuration();
    const int extra = qBound(0, int(text.size()) - 100, 500);
    QTimer::singleShot(duration > 0 ? duration : 10000 + 40 * extra, this, &QWidget::close);
  }

  QWidget* owner() const { return owner_; }
  QRect area() const { return area_; }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillPath(shape_, palette().window());
    p.setPen(palette().windowText().color());
    p.translate(textOrigin_);
    for (int i = 0; i < layout_.lineCount(); ++i) {
      const auto line = layout_.lineAt(i);
      if (!elidedLine_.isEmpty() && i == layout_.lineCount() - 1)
        p.drawText(QPointF(0, line.y() + line.ascent()), elidedLine_);
      else
        line.draw(&p, {});
    }
  }

 private:
  void place(const QRect& target, const QRect& bounds, const QString& text, Placement placement) {
    const int above = target.top() - bounds.top() - gap;
    const int below = bounds.bottom() - target.bottom() - gap;
    const int left = target.left() - bounds.left() - gap;
    const int right = bounds.right() - target.right() - gap;
    const bool centered = placement == Placement::Center;
    // A compact capture toolbar may only have room beside the button.
    const int lineHeight = fontMetrics().height();
    const bool side = !centered && qMax(above, below) < lineHeight + 2 * paddingY + arrow &&
                      qMax(left, right) > lineHeight + 2 * paddingX + arrow;
    const int roomX = side ? qMax(left, right) - arrow : bounds.width();
    const int roomY = side || centered ? bounds.height() : qMax(above, below) - arrow;
    const auto size = layoutText(text, qMin(360, roomX - 2 * paddingX), roomY - 2 * paddingY);
    const int w = size.width() + 2 * paddingX + (side ? arrow : 0);
    const int h = size.height() + 2 * paddingY + (side || centered ? 0 : arrow);
    const QPoint center = target.topLeft() + QPoint(target.width() / 2, target.height() / 2);
    int x = center.x() - w / 2;
    int y = center.y() - h / 2;
    const bool onLeft = left > right;
    const bool onTop = placement == Placement::Above ? above >= h || above > below
                                                     : below < h && above > below;
    if (side)
      x = onLeft ? target.left() - gap - w : target.right() + 1 + gap;
    else if (!centered)
      y = onTop ? target.top() - gap - h : target.bottom() + 1 + gap;
    x = qBound(bounds.left(), x, bounds.right() + 1 - w);
    y = qBound(bounds.top(), y, bounds.bottom() + 1 - h);
    setGeometry(x, y, w, h);

    QRect body = rect();
    QTransform transform;
    if (side) {
      body.adjust(onLeft ? 0 : arrow, 0, onLeft ? -arrow : 0, 0);
      const int offset = qBound(radius + arrow, center.y() - y, h - radius - arrow);
      transform.translate(onLeft ? w : 0, offset).rotate(onLeft ? 90 : -90);
    } else if (!centered) {
      body.adjust(0, onTop ? 0 : arrow, 0, onTop ? -arrow : 0);
      const int offset = qBound(radius + arrow, center.x() - x, w - radius - arrow);
      transform.translate(offset, onTop ? h : 0).rotate(onTop ? 180 : 0);
    }
    textOrigin_ = body.topLeft() + QPoint(paddingX, paddingY);
    shape_.addRoundedRect(body, radius, radius);
    if (!centered) {
      QPainterPath pointer;
      pointer.moveTo(-arrow, arrow);
      pointer.lineTo(-1, 1);
      pointer.quadTo(0, 0, 1, 1);
      pointer.lineTo(arrow, arrow);
      shape_ = shape_.united(transform.map(pointer));
    }
  }

  QSize layoutText(QString text, int maxWidth, int maxHeight) {
    // Keep newlines and literal markup in clipboard previews. Long file names
    // and paths may have no spaces at which to wrap.
    text.replace("\r\n", "\n").replace('\n', QChar::LineSeparator);
    layout_.setFont(font());
    layout_.setText(text);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout_.setTextOption(option);
    layout_.beginLayout();
    qreal width = 0, height = 0;
    while (true) {
      auto line = layout_.createLine();
      if (!line.isValid()) break;
      line.setLineWidth(maxWidth);
      line.setPosition({0, height});
      height += line.height();
      if (height + line.height() > maxHeight && line.textStart() + line.textLength() < text.size()) {
        const auto last = text.mid(line.textStart(), line.textLength()).trimmed() + QStringLiteral("…");
        elidedLine_ = fontMetrics().elidedText(last, Qt::ElideRight, maxWidth);
        width = qMax<qreal>(width, fontMetrics().horizontalAdvance(elidedLine_));
        break;
      }
      width = qMax(width, line.naturalTextWidth());
    }
    layout_.endLayout();
    return {qCeil(width), qCeil(height)};
  }

  QPointer<QWidget> owner_;
  QRect area_;
  QTextLayout layout_;
  QString elidedLine_;
  QPainterPath shape_;
  QPoint textOrigin_;
};

QPointer<Bubble> current;

void display(QWidget* owner, const QRect& area, const QString& text, Placement placement) {
  hideText();
  if (!owner || !owner->isVisible() || text.isEmpty() || area.isEmpty()) return;
  // A toolbar button may be nested in several rows. Stay in the owner's
  // native window even when that window has a parent on another display.
  auto* panel = owner->isWindow() ? nullptr : owner->parentWidget();
  while (panel && !panel->property(embedded).toBool())
    panel = panel->isWindow() ? nullptr : panel->parentWidget();
  current = new Bubble(owner, area, text, placement, panel);
  current->show();
}

bool hover(QWidget* widget, const QPoint& pos) {
  auto area = widget->rect();
  QString text = widget->toolTip();
  auto* view = qobject_cast<QAbstractItemView*>(widget->parentWidget());
  const bool inView = view && view->viewport() == widget && view->model();
  if (inView) {
    if (auto* header = qobject_cast<QHeaderView*>(view)) {
      const int section = header->logicalIndexAt(pos);
      if (section < 0) return false;
      text = header->model()->headerData(section, header->orientation(), Qt::ToolTipRole).toString();
      const int start = header->sectionViewportPosition(section);
      const int size = header->sectionSize(section);
      if (header->orientation() == Qt::Horizontal)
        area = QRect(start, 0, size, widget->height());
      else
        area = QRect(0, start, widget->width(), size);
    } else {
      const auto index = view->indexAt(pos);
      if (!index.isValid()) return false;
      text = index.data(Qt::ToolTipRole).toString();
      area = view->visualRect(index);
    }
    area &= widget->rect();
  }
  if (text.isEmpty() || area.isEmpty()) return false;
  if (current && current->isVisible() && current->owner() == widget &&
      current->area() == area && current->accessibleName() == text) return true;
  display(widget, area, text, Placement::Below);
  if (current && inView) {
    // A refresh can replace a clipboard preview without moving the pointer.
    QObject::connect(view->model(), &QAbstractItemModel::modelAboutToBeReset,
                     current, &QWidget::close);
    QObject::connect(view->model(), &QAbstractItemModel::rowsAboutToBeRemoved,
                     current, &QWidget::close);
  }
  return true;
}

class ToolTipFilter final : public QObject {
 public:
  using QObject::QObject;

 protected:
  bool eventFilter(QObject* object, QEvent* event) override {
    if (event->type() == QEvent::ToolTip && object->isWidgetType()) {
      if (!hover(static_cast<QWidget*>(object), static_cast<QHelpEvent*>(event)->pos()))
        return false;
      event->accept();
      return true;
    }
    if (!current || !current->isVisible()) return false;
    auto* owner = current->owner();
    if (!owner) return false;
    switch (event->type()) {
      case QEvent::MouseButtonPress:
      case QEvent::Wheel:
      case QEvent::KeyPress:
      case QEvent::ApplicationDeactivate:
        hideText();
        break;
      case QEvent::Move:
      case QEvent::Resize:
      case QEvent::Hide:
      case QEvent::WindowDeactivate:
        if (object == owner || object == owner->window()) hideText();
        break;
      case QEvent::ToolTipChange:
        if (object == owner && owner->toolTip() != current->accessibleName()) hideText();
        break;
      case QEvent::Leave:
        if (object == owner) hideText();
        break;
      case QEvent::MouseMove:
        if (object == owner && !current->area().contains(static_cast<QMouseEvent*>(event)->pos()))
          hideText();
        break;
      default:
        break;
    }
    return false;
  }
};
}  // namespace

void install() {
  qApp->installEventFilter(new ToolTipFilter(qApp));
}

void embedIn(QWidget* panel) {
  panel->setProperty(embedded, true);
}

void showText(QWidget* anchor, const QString& text, Placement placement) {
  display(anchor, anchor ? anchor->rect() : QRect(), text, placement);
}

void hideText() {
  if (!current) return;
  auto* tip = current.data();
  current.clear();
  tip->close();
}
}  // namespace AppToolTip
