#pragma once

#include <QStyledItemDelegate>
#include <QTableView>
#include <QTableWidget>

#include <utility>

namespace AppItemView {

// Single-column lists and trees keep their own delegates and drag/drop rules.
void setupRows(QAbstractItemView* view);

struct Column {
  QString id;  // stable across translations
  int width;   // zero shares the remaining space until manually resized
  bool visible = true;
  bool required = false;
};

// Custom cell painters only supply the content. The selection background is
// shared with ordinary cells even while another control has keyboard focus.
class TableDelegate : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter*, const QStyleOptionViewItem&, const QModelIndex&) const final;

 protected:
  virtual void paintContents(QPainter*, const QStyleOptionViewItem&, const QModelIndex&) const;
};

namespace Detail {
void setupTable(QTableView* view, QVector<Column> columns, int defaultSort);
QRect trailingArea(const QTableView* view);
void paintTrailingArea(QTableView* view, QPaintEvent* event);
}  // namespace Detail

// QTableWidget owns its model, while a QTableView can page results from a
// custom one. Keep the same interaction and hit testing for both.
template <typename Base>
class Table final : public Base {
 public:
  explicit Table(QWidget* parent = nullptr) : Base(parent) {
    this->setProperty("rowTable", true);
  }

  void setupColumns(QVector<Column> columns, int defaultSort = -1) {
    Detail::setupTable(this, std::move(columns), defaultSort);
  }

  QModelIndex indexAt(const QPoint& point) const override {
    auto index = Base::indexAt(point);
    if (!index.isValid() && Detail::trailingArea(this).contains(point)) {
      const int row = this->rowAt(point.y());
      if (row >= 0) {
        for (int col = 0; col < this->model()->columnCount(); ++col)
          if (!this->isColumnHidden(col)) return this->model()->index(row, col);
      }
    }
    return index;
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    Base::paintEvent(event);
    Detail::paintTrailingArea(this, event);
  }

  void selectionChanged(const QItemSelection& selected, const QItemSelection& deselected) override {
    Base::selectionChanged(selected, deselected);
    this->viewport()->update(Detail::trailingArea(this));
  }
};

using TableView = Table<QTableView>;
using TableWidget = Table<QTableWidget>;
}  // namespace AppItemView
