#include "AppItemView.h"

#include "ui/menu/AppMenu.h"

#include <QAction>
#include <QCoreApplication>
#include <QHeaderView>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QTreeView>

namespace AppItemView {
void setupRows(QAbstractItemView* view) {
  view->setSelectionBehavior(QAbstractItemView::SelectRows);
  view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  view->setMouseTracking(true);
  if (auto* list = qobject_cast<QListView*>(view)) {
    list->setWrapping(false);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  } else if (auto* tree = qobject_cast<QTreeView*>(view)) {
    tree->setAllColumnsShowFocus(true);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  }
}

namespace {
constexpr auto hoverProperty = "appHoveredRow";

class TableColumns final : public QObject {
  Q_DECLARE_TR_FUNCTIONS(AppItemView)

 public:
  TableColumns(QTableView* view, QVector<Column> columns, int defaultSort)
      : QObject(view), view_(view), header_(view->horizontalHeader()),
        columns_(std::move(columns)), defaultSort_(defaultSort) {
    Q_ASSERT(view->model() && header_->count() == columns_.size());
    Q_ASSERT(!view->objectName().isEmpty());
    settings_.beginGroup("itemViews/" + view->objectName());
    setupRows(view);
    view->setShowGrid(false);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setItemDelegate(new TableDelegate(view));
    view->verticalHeader()->hide();
    header_->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    header_->setHighlightSections(false);
    header_->setMinimumSectionSize(64);
    header_->setMaximumSectionSize(8192);
    header_->setStretchLastSection(false);
    header_->setSectionResizeMode(QHeaderView::Interactive);
    // Double-click and both fit commands must not fetch the whole model.
    header_->setResizeContentsPrecision(100);
    header_->setSortIndicator(defaultSort_, Qt::AscendingOrder);
    view->setSortingEnabled(true);
    header_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header_, &QHeaderView::customContextMenuRequested, this, &TableColumns::menu);
    connect(header_, &QHeaderView::sectionResized, this, [this](int col, int before, int width) {
      if (arranging_ || !before || !width || header_->isSectionHidden(col)) return;
      // Keep the divider under the pointer. Only automatic columns to its
      // right can absorb this change without moving the column's left edge.
      for (int i = 0; i < col; ++i)
        if (!widths_[i] && !view_->isColumnHidden(i)) rememberWidth(i, view_->columnWidth(i));
      rememberWidth(col, width);
      layout();
    });
    auto* fit = new QShortcut(fitKey(), view);
    fit->setContext(Qt::WindowShortcut);
    connect(fit, &QShortcut::activated, view, &QTableView::resizeColumnsToContents);
    view->setProperty(hoverProperty, -1);
    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
      if (hoverY_ >= 0) hover(hoverY_);
    });
    connect(view->model(), &QAbstractItemModel::modelReset, this, [this] { hover(-1); });
    view->viewport()->installEventFilter(this);
    restore();
  }

 protected:
  bool eventFilter(QObject*, QEvent* event) override {
    switch (event->type()) {
      case QEvent::Show:
      case QEvent::Resize:
        layout();
        break;
      case QEvent::MouseMove:
        hover(static_cast<QMouseEvent*>(event)->pos().y());
        break;
      case QEvent::Leave:
        hover(-1);
        break;
      default: break;
    }
    return false;
  }

 private:
  static QKeySequence fitKey() {
    return QKeySequence(int(Qt::CTRL) | int(Qt::KeypadModifier) | int(Qt::Key_Plus));
  }

  void hover(int y) {
    hoverY_ = y;
    const int row = y < 0 ? -1 : view_->rowAt(y);
    const int old = view_->property(hoverProperty).toInt();
    if (old == row) return;
    view_->setProperty(hoverProperty, row);
    auto* viewport = view_->viewport();
    for (int r : {old, row})
      if (r >= 0 && r < view_->model()->rowCount())
        viewport->update(0, view_->rowViewportPosition(r), viewport->width(), view_->rowHeight(r));
  }

  void rememberWidth(int col, int width) {
    widths_[col] = width;
    settings_.setValue(columns_[col].id + "/width", width);
  }

  void restore() {
    arranging_ = true;
    widths_.resize(columns_.size());
    for (int col = 0; col < columns_.size(); ++col) {
      const auto& spec = columns_[col];
      const int width = settings_.value(spec.id + "/width").toInt();
      widths_[col] = width >= header_->minimumSectionSize() && width <= header_->maximumSectionSize()
                         ? width : spec.width;
      const bool visible = spec.required || settings_.value(spec.id + "/visible", spec.visible).toBool();
      view_->setColumnHidden(col, !visible);
    }
    if (header_->hiddenSectionCount() == header_->count()) view_->showColumn(0);
    const auto current = view_->currentIndex();
    if (current.isValid() && view_->isColumnHidden(current.column())) {
      int col = current.column();
      while (col > 0 && view_->isColumnHidden(col)) --col;
      while (view_->isColumnHidden(col)) ++col;
      view_->selectionModel()->setCurrentIndex(current.sibling(current.row(), col),
                                                QItemSelectionModel::NoUpdate);
    }
    arranging_ = false;
    layout();
  }

  void layout() {
    if (arranging_) return;
    arranging_ = true;
    int available = view_->viewport()->width(), flexible = 0;
    for (int col = 0; col < widths_.size(); ++col) {
      if (view_->isColumnHidden(col)) continue;
      if (widths_[col]) available -= widths_[col];
      else ++flexible;
    }
    for (int col = 0; col < widths_.size(); ++col) {
      if (view_->isColumnHidden(col)) continue;
      int width = widths_[col];
      if (!width) {
        width = qMax(160, available / flexible--);
        available -= width;
      }
      view_->setColumnWidth(col, width);
    }
    arranging_ = false;
  }

  void menu(const QPoint& pos) {
    const int section = header_->logicalIndexAt(pos);
    auto* menu = new AppMenu(header_);
    menu->setObjectName("columnMenu");
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    menu->addAction(tr("Fit this column"), this, [this, section] {
      view_->resizeColumnToContents(section);
    })->setEnabled(section >= 0);
    menu->addAction(tr("Fit all columns") + '\t' + fitKey().toString(QKeySequence::NativeText),
                    view_, &QTableView::resizeColumnsToContents);
    menu->addSeparator();
    for (int col = 0; col < columns_.size(); ++col) {
      const auto title = view_->model()->headerData(col, Qt::Horizontal).toString();
      auto* action = menu->addAction(title);
      action->setObjectName(columns_[col].id);
      action->setCheckable(true);
      const bool visible = !view_->isColumnHidden(col);
      action->setChecked(visible);
      action->setEnabled(!columns_[col].required &&
                         (!visible || header_->count() - header_->hiddenSectionCount() > 1));
      connect(action, &QAction::triggered, this, [this, col](bool on) {
        settings_.setValue(columns_[col].id + "/visible", on);
        restore();
        if (!on && col == header_->sortIndicatorSection())
          view_->sortByColumn(defaultSort_, Qt::AscendingOrder);
      });
    }
    menu->addSeparator();
    menu->addAction(tr("Restore default order"), this, [this] {
      view_->sortByColumn(defaultSort_, Qt::AscendingOrder);
    })->setEnabled(header_->sortIndicatorSection() != defaultSort_ ||
                   header_->sortIndicatorOrder() != Qt::AscendingOrder);
    menu->addAction(tr("Reset columns"), this, [this] {
      settings_.remove(QString());
      restore();
      view_->sortByColumn(defaultSort_, Qt::AscendingOrder);
    });
    menu->popup(header_->viewport()->mapToGlobal(pos));
  }

  QTableView* view_;
  QHeaderView* header_;
  const QVector<Column> columns_;
  const int defaultSort_;
  QSettings settings_;
  QVector<int> widths_;
  int hoverY_ = -1;
  bool arranging_ = false;
};

void background(QPainter* p, const QRect& rect, const QPalette& palette, bool selected, bool hover) {
  if (selected) p->fillRect(rect, palette.highlight());
  else if (hover) p->fillRect(rect, QColor("#21293c"));
}
}  // namespace

void TableDelegate::paint(QPainter* p, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const {
  auto cell = option;
  cell.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
  const bool hover = cell.widget && cell.widget->property(hoverProperty).toInt() == index.row();
  background(p, cell.rect, cell.palette, cell.state & QStyle::State_Selected, hover);
  paintContents(p, cell, index);
}

void TableDelegate::paintContents(QPainter* p, const QStyleOptionViewItem& option,
                                  const QModelIndex& index) const {
  QStyledItemDelegate::paint(p, option, index);
}

void Detail::setupTable(QTableView* view, QVector<Column> columns, int defaultSort) {
  new TableColumns(view, std::move(columns), defaultSort);
}

QRect Detail::trailingArea(const QTableView* view) {
  const int used = view->horizontalHeader()->length();
  const auto rect = view->viewport()->rect();
  if (used >= rect.width()) return {};
  return view->isRightToLeft() ? rect.adjusted(0, 0, -used, 0) : rect.adjusted(used, 0, 0, 0);
}

void Detail::paintTrailingArea(QTableView* view, QPaintEvent* event) {
  const auto area = trailingArea(view).intersected(event->rect());
  if (area.isEmpty() || !view->selectionModel()) return;
  QPainter p(view->viewport());
  const int hover = view->property(hoverProperty).toInt();
  for (int y = area.top(); y <= area.bottom();) {
    const int row = view->rowAt(y);
    if (row < 0) break;
    const QRect rect(area.left(), view->rowViewportPosition(row), area.width(), view->rowHeight(row));
    if (view->alternatingRowColors() && row % 2) p.fillRect(rect, view->palette().alternateBase());
    background(&p, rect, view->palette(), view->selectionModel()->isRowSelected(row), hover == row);
    y = rect.bottom() + 1;
  }
}
}  // namespace AppItemView
