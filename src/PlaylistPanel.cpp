#include "PlaylistPanel.h"

#include "PlaylistModel.h"
#include "ThumbnailLoader.h"

#include <QAbstractItemView>
#include <QAbstractItemModel>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QDropEvent>
#include <QMimeData>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QListView>
#include <QMap>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QScrollBar>
#include <QTimer>
#include <QToolTip>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

class FolderTreeModel final : public QAbstractItemModel {
 public:
  explicit FolderTreeModel(QObject* parent = nullptr) : QAbstractItemModel(parent) {}

  void rebuild(PlaylistModel* source, QSortFilterProxyModel* filter = nullptr) {
    beginResetModel();
    source_ = source;
    folders_.clear();
    QMap<QString, QVector<int>> grouped;
    if (source_) {
      const int count = filter ? filter->rowCount() : source_->rowCount();
      for (int i = 0; i < count; ++i) {
        const int row = filter ? filter->mapToSource(filter->index(i, 0)).row() : i;
        grouped[QFileInfo(source_->fileAt(row)).absolutePath()].push_back(row);
      }
    }
    for (auto iterator = grouped.cbegin(); iterator != grouped.cend(); ++iterator)
      folders_.push_back({iterator.key(), iterator.value()});
    endResetModel();
  }

  QModelIndex index(int row, int column,
                    const QModelIndex& parent = {}) const override {
    if (column != 0 || row < 0) return {};
    if (!parent.isValid()) {
      return row < folders_.size() ? createIndex(row, column, quintptr{0})
                                   : QModelIndex();
    }
    if (parent.internalId() != 0 || parent.row() >= folders_.size()) return {};
    return row < folders_[parent.row()].sourceRows.size()
               ? createIndex(row, column, quintptr(parent.row() + 1))
               : QModelIndex();
  }

  QModelIndex parent(const QModelIndex& child) const override {
    if (!child.isValid() || child.internalId() == 0) return {};
    const int folderRow = static_cast<int>(child.internalId()) - 1;
    return folderRow >= 0 && folderRow < folders_.size()
               ? createIndex(folderRow, 0, quintptr{0})
               : QModelIndex();
  }

  int rowCount(const QModelIndex& parent = {}) const override {
    if (!parent.isValid()) return folders_.size();
    if (parent.internalId() != 0 || parent.row() >= folders_.size()) return 0;
    return folders_[parent.row()].sourceRows.size();
  }

  int columnCount(const QModelIndex& = {}) const override { return 1; }

  QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid()) return {};
    if (index.internalId() == 0) {
      if (index.row() >= folders_.size()) return {};
      if (role == Qt::DisplayRole || role == Qt::ToolTipRole)
        return folders_[index.row()].path;
      return {};
    }
    const int row = sourceRow(index);
    if (!source_ || row < 0) return {};
    if (role == Qt::DisplayRole) {
      return QStringLiteral("%1%2")
          .arg(source_->isFavorite(row) ? QStringLiteral("★  ") : QString(),
               QFileInfo(source_->fileAt(row)).fileName());
    }
    if (role == Qt::ToolTipRole) return source_->fileAt(row);
    if (role == Qt::ForegroundRole && source_->isFavorite(row))
      return QColor(255, 200, 76);
    return source_->data(source_->index(row), role);
  }

  QModelIndex folderForRow(int row) const {
    if (!source_ || row < 0 || row >= source_->rowCount()) return {};
    const auto path = QFileInfo(source_->fileAt(row)).absolutePath();
    for (int i = 0; i < folders_.size(); ++i)
      if (folders_[i].path == path) return index(i, 0);
    return {};
  }

  QModelIndex forRow(int row) const {
    const auto folder = folderForRow(row);
    if (!folder.isValid()) return {};
    return index(folders_[folder.row()].sourceRows.indexOf(row), 0, folder);
  }

  int sourceRow(const QModelIndex& index) const {
    if (!index.isValid() || index.internalId() == 0) return -1;
    const int folderRow = static_cast<int>(index.internalId()) - 1;
    if (folderRow < 0 || folderRow >= folders_.size() || index.row() < 0 ||
        index.row() >= folders_[folderRow].sourceRows.size()) return -1;
    return folders_[folderRow].sourceRows[index.row()];
  }

 private:
  struct Folder {
    QString path;
    QVector<int> sourceRows;
  };
  PlaylistModel* source_ = nullptr;
  QVector<Folder> folders_;
};

class MediaFilter final : public QSortFilterProxyModel {
 public:
  using QSortFilterProxyModel::QSortFilterProxyModel;

  void configure(int mode, QString text, int order, const QString& directory,
                 const QStringList& captures) {
    mode_ = mode;
    text_ = text.trimmed();
    directory_ = QDir::cleanPath(directory);
    captures_ = captures;
    const bool recent = order == 0 && (mode == 3 || mode == 4);
    byTime_ = recent || order >= 3;
    const bool descending = recent || order == 2 || order == 3;
    modified_.clear();
    invalidate();
    sort(!recent && order == 0 ? -1 : 0,
         descending ? Qt::DescendingOrder : Qt::AscendingOrder);
  }

 protected:
  bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
    if (!sourceModel()) return false;
    const auto index = sourceModel()->index(row, 0, parent);
    if (mode_ == 1 && !index.data(PlaylistModel::FavoriteRole).toBool()) return false;
    const QFileInfo file(index.data(PlaylistModel::FilePathRole).toString());
    if (!text_.isEmpty() && !file.fileName().contains(text_, Qt::CaseInsensitive)) return false;
    if (mode_ == 3 || mode_ == 4) {
      const auto dir = file.absolutePath();
      if (dir == directory_) return true;
      // Custom folders can also contain unrelated user files. Recognise only
      // our recordings there, including those from earlier save locations.
      return captures_.contains(dir) &&
             file.fileName().startsWith(QStringLiteral("AsterViewX Recording ")) &&
             file.suffix().compare(mode_ == 3 ? "gif" : "mp4", Qt::CaseInsensitive) == 0;
    }
    return true;
  }

  bool lessThan(const QModelIndex& left, const QModelIndex& right) const override {
    const QFileInfo a(left.data(PlaylistModel::FilePathRole).toString());
    const QFileInfo b(right.data(PlaylistModel::FilePathRole).toString());
    if (byTime_) {
      const auto time = [this](const QFileInfo& file) {
        const auto path = file.filePath();
        if (!modified_.contains(path)) modified_.insert(path, file.lastModified().toMSecsSinceEpoch());
        return modified_.value(path);
      };
      const qint64 t1 = time(a);
      const qint64 t2 = time(b);
      if (t1 != t2) return t1 < t2;
    }
    const int names = a.fileName().compare(b.fileName(), Qt::CaseInsensitive);
    return names == 0 ? a.filePath() < b.filePath() : names < 0;
  }

 private:
  int mode_ = 0;
  bool byTime_ = false;
  QString text_;
  QString directory_;
  QStringList captures_;
  mutable QHash<QString, qint64> modified_;
};

namespace {

class MediaList final : public QListView {
 public:
  using QListView::QListView;
 protected:
  void dropEvent(QDropEvent* event) override {
    if (event->source() != this || !currentIndex().isValid()) {
      event->ignore();
      return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPoint point = event->position().toPoint();
#else
    const QPoint point = event->pos();
#endif
    const QModelIndex target = indexAt(point);
    int row = target.isValid() ? target.row() : model()->rowCount();
    if (target.isValid() && point.y() > visualRect(target).center().y()) ++row;
    // The model already moved the row. Do not ask Qt to remove it a second time.
    if (model()->moveRow({}, currentIndex().row(), {}, row)) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
    } else event->ignore();
  }
};

QString durationText(qint64 milliseconds) {
  if (milliseconds <= 0) return QStringLiteral("--:--");
  const qint64 seconds = milliseconds / 1000;
  const qint64 hours = seconds / 3600;
  const qint64 minutes = (seconds % 3600) / 60;
  const qint64 remainder = seconds % 60;
  if (hours > 0) {
    return QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(remainder, 2, 10, QLatin1Char('0'));
  }
  return QStringLiteral("%1:%2")
      .arg(minutes, 2, 10, QLatin1Char('0'))
      .arg(remainder, 2, 10, QLatin1Char('0'));
}

class PlaylistItemDelegate final : public QStyledItemDelegate {
 public:
  explicit PlaylistItemDelegate(std::function<QPixmap(const QString&)> thumbnail,
                                QObject* parent = nullptr)
      : QStyledItemDelegate(parent), thumbnail_(std::move(thumbnail)) {}

  QSize sizeHint(const QStyleOptionViewItem& option,
                 const QModelIndex& index) const override {
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(option.widget && option.widget->property("imageList").toBool() ? 60 : 54);
    if (option.widget) size.setWidth(option.widget->width());
    return size;
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& sourceOption,
             const QModelIndex& index) const override {
    QStyleOptionViewItem option(sourceOption);
    initStyleOption(&option, index);
    const QWidget* widget = option.widget;

    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
    const bool missing = index.data(PlaylistModel::MissingRole).toBool();
    const bool current = index.data(PlaylistModel::CurrentRole).toBool();
    const bool favorite = index.data(PlaylistModel::FavoriteRole).toBool();
    const bool imageList = widget && widget->property("imageList").toBool();

    // Avoid QStyle::CE_ItemViewItem here.  On macOS it composites the native
    // selection surface across the transparent styled QListView, which makes
    // the complete viewport flash whenever the current row changes.  The
    // playlist has its own visual treatment, so draw the two states directly.
    painter->save();
    if (current || selected) {
      painter->setPen(Qt::NoPen);
      painter->setBrush(QColor(107, 125, 255, 58));
      painter->drawRoundedRect(sourceOption.rect.adjusted(4, 1, -4, -1), 7, 7);
    } else if (hovered) {
      painter->setPen(Qt::NoPen);
      painter->setBrush(QColor(255, 255, 255, 18));
      painter->drawRoundedRect(sourceOption.rect.adjusted(4, 1, -4, -1), 7, 7);
    }
    painter->restore();

    QRect content = sourceOption.rect.adjusted(10, 5, -8, -5);
    if (widget) content.setRight(std::min(content.right(), widget->width() - 12));
    if (favorite) {
      const QRect favoriteRect(content.right() - 20, content.top(), 20, 22);
      painter->save();
      painter->setPen(QColor(255, 200, 76));
      QFont favoriteFont = painter->font();
      favoriteFont.setPixelSize(15);
      painter->setFont(favoriteFont);
      painter->drawText(favoriteRect, Qt::AlignCenter, QStringLiteral("★"));
      painter->restore();
      content.setRight(favoriteRect.left() - 5);
    }
    const QString fileName = QFileInfo(
        index.data(PlaylistModel::FilePathRole).toString()).fileName();
    const QString title = (current ? QStringLiteral("▶  ") : QString()) + fileName;

    {
      const QRect thumbRect(content.left(), content.top(), imageList ? 48 : 64,
                            imageList ? 48 : 40);
      const QPixmap thumbnail = thumbnail_(index.data(PlaylistModel::FilePathRole).toString());
      painter->save();
      painter->setRenderHint(QPainter::SmoothPixmapTransform);
      painter->setBrush(QColor(43, 45, 52));
      painter->setPen(Qt::NoPen);
      painter->drawRoundedRect(thumbRect, 4, 4);
      if (!thumbnail.isNull()) {
        const QSize scaled = thumbnail.size().scaled(thumbRect.size(), Qt::KeepAspectRatio);
        const QRect target(QPoint(thumbRect.center().x() - scaled.width() / 2,
                                  thumbRect.center().y() - scaled.height() / 2), scaled);
        painter->drawPixmap(target, thumbnail);
      } else {
        painter->setPen(QColor(151, 155, 168));
        painter->drawText(thumbRect, Qt::AlignCenter, imageList ? QStringLiteral("▧") : QStringLiteral("▶"));
      }
      painter->restore();
      content.setLeft(thumbRect.right() + 9);
    }
    const QRect titleRect(content.left(), content.top(), content.width(), 24);
    const QRect detailRect(content.left(), content.top() + 25, content.width(), 18);

    painter->save();
    painter->setPen((current || selected) ? option.palette.highlightedText().color()
                                           : option.palette.text().color());
    painter->drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter,
                      option.fontMetrics.elidedText(title, Qt::ElideRight,
                                                    titleRect.width()));
    painter->setPen(missing ? QColor(255, 112, 112)
                            : ((current || selected) ? option.palette.highlightedText().color()
                                                     : QColor(170, 172, 180)));
    painter->drawText(detailRect, Qt::AlignLeft | Qt::AlignVCenter,
                      missing ? QObject::tr("File missing")
                              : (imageList ? QObject::tr("Image")
                                           : durationText(index.data(PlaylistModel::DurationRole).toLongLong())));
    painter->restore();
  }

  bool helpEvent(QHelpEvent* event, QAbstractItemView* view,
                 const QStyleOptionViewItem& option,
                 const QModelIndex& index) override {
    if (!event || !view || !index.isValid() || event->type() != QEvent::ToolTip) {
      return QStyledItemDelegate::helpEvent(event, view, option, index);
    }
    const QString fileName = QFileInfo(
        index.data(PlaylistModel::FilePathRole).toString()).fileName();
    const bool current = index.data(PlaylistModel::CurrentRole).toBool();
    const QString title = (current ? QStringLiteral("▶  ") : QString()) + fileName;
    const int availableWidth = std::max(0, view->viewport()->width() - 106);
    if (option.fontMetrics.horizontalAdvance(title) <= availableWidth) {
      QToolTip::hideText();
      return true;
    }
    QToolTip::showText(event->globalPos(), fileName, view, option.rect);
    return true;
  }

 private:
  std::function<QPixmap(const QString&)> thumbnail_;
};

}  // namespace

PlaylistPanel::PlaylistPanel(PlaylistModel* model, QWidget* parent)
    : QWidget(parent), model_(model) {
  setObjectName("playlistPanel");
  setMinimumWidth(300);
  setMaximumWidth(360);
  setStyleSheet(
      "#playlistPanel { background: #17181c; border: none; }"
      "QListView { background: transparent; border: none; color: #d7d8dc;"
      " outline: none; padding: 4px; }"
      "QListView::item { min-height: 48px; border-radius: 7px; padding: 5px 8px; }"
      "QListView::item:hover { background: rgba(255,255,255,18); }"
      "QListView::item:selected { background: rgba(107,125,255,58); color: white; }"
      "QScrollBar:vertical { border: none; background: transparent; width: 6px;"
      " margin: 0; }"
      "QScrollBar::handle:vertical { background: rgba(245,245,245,28); border: none;"
      " border-radius: 2px; min-height: 40px; width: 4px; }"
      "QScrollBar::handle:vertical:hover { background: rgba(245,245,245,56); }"
      "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {"
      " background: transparent; height: 0; }"
      "QScrollBar::up-arrow:vertical, QScrollBar::down-arrow:vertical {"
      " background: transparent; width: 0; height: 0; }"
      "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {"
      " background: transparent; }"
      "QScrollBar:horizontal { border: none; background: transparent; height: 6px;"
      " margin: 0; }"
      "QScrollBar::handle:horizontal { background: rgba(245,245,245,28); border: none;"
      " border-radius: 3px; min-width: 40px; height: 6px; }"
      "QScrollBar::handle:horizontal:hover { background: rgba(245,245,245,56); }"
      "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {"
      " background: transparent; width: 0; }"
      "QScrollBar::left-arrow:horizontal, QScrollBar::right-arrow:horizontal,"
      " QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {"
      " background: transparent; width: 0; height: 0; }"
      "QPushButton { color: #e7e7e9; background: #282a30; border: none;"
      " border-radius: 6px; min-height: 28px; padding: 0 9px; }"
      "QPushButton:hover { background: #353840; }"
      "QPushButton#mediaTab, QPushButton#browseTab { background: transparent;"
      " color: #9699a4; border-radius: 5px; font-weight: 500; }"
      "QPushButton#mediaTab:checked { background: #30333b; color: white;"
      " font-weight: 600; }"
      "#browseSection { background: rgba(255,255,255,8);"
      " border-top: 1px solid #343740; border-bottom: none; }"
      "#mediaTabDivider { background: #3b3e47; border: none; }"
      "QPushButton#browseTab { padding: 0 4px; }"
      "QLineEdit, QComboBox { background: #24262e; color: #f1f2f6; border: 1px solid #373a45;"
      " border-radius: 5px; padding: 4px 6px; min-height: 20px; }"
      "QLineEdit:focus { border-color: #7887ff; }"
      "QComboBox QAbstractItemView { background: #24262e; color: white; selection-background-color: #424866; }"
      "QPushButton#browseTab:checked { color: #aeb8ff;"
      " border-bottom: 2px solid #7887ff; border-radius: 0; }"
      "QTreeView { background: transparent; border: none; color: #d7d8dc;"
      " outline: none; }"
      "QTreeView::item { min-height: 26px; padding: 2px; }"
      "QTreeView::item:selected { background: rgba(107,125,255,58); }"
      "QTreeView::branch:closed:has-children {"
      " image: url(:/player-icons/tree-collapsed.svg); }"
      "QTreeView::branch:open:has-children {"
      " image: url(:/player-icons/tree-expanded.svg); }"
      "QPushButton#playlistIconButton { border-radius: 16px; min-width: 32px; max-width: 32px;"
      " min-height: 32px; max-height: 32px; padding: 0; }"
      "QPushButton#playlistCloseButton { background: transparent; padding: 0; }"
      "QPushButton#playlistCloseButton:hover { background: rgba(255,255,255,28); }");

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(8);
  auto* close = new QPushButton(this);
  close->setObjectName("playlistCloseButton");
  close->setIcon(QIcon(":/player-icons/close.svg"));
  close->setIconSize(QSize(18, 18));
  close->setToolTip(tr("Close playlist"));
  close->setFixedSize(28, 28);
  auto* tabs = new QHBoxLayout;
  videoListButton_ = new QPushButton(tr("Videos"), this);
  imageListButton_ = new QPushButton(tr("Images"), this);
  videoListButton_->setObjectName("mediaTab");
  imageListButton_->setObjectName("mediaTab");
  videoListButton_->setCheckable(true);
  imageListButton_->setCheckable(true);
  auto* mediaTabs = new QButtonGroup(this);
  mediaTabs->setExclusive(true);
  mediaTabs->addButton(videoListButton_);
  mediaTabs->addButton(imageListButton_);
  tabs->addWidget(videoListButton_);
  auto* mediaTabDivider = new QFrame(this);
  mediaTabDivider->setObjectName("mediaTabDivider");
  mediaTabDivider->setFixedSize(1, 20);
  tabs->addWidget(mediaTabDivider, 0, Qt::AlignVCenter);
  tabs->addWidget(imageListButton_);
  tabs->addStretch();
  tabs->addWidget(close);
  layout->addLayout(tabs);

  auto* browseSection = new QWidget(this);
  browseSection->setObjectName("browseSection");
  auto* browseSectionLayout = new QVBoxLayout(browseSection);
  browseSectionLayout->setContentsMargins(8, 3, 8, 3);
  browseSectionLayout->setSpacing(0);
  auto* browseTabs = new QHBoxLayout;
  browseTabs->setContentsMargins(0, 0, 0, 0);
  browseTabs->setSpacing(5);
  allButton_ = new QPushButton(tr("All"), this);
  favoritesButton_ = new QPushButton(tr("Favorites"), this);
  foldersButton_ = new QPushButton(tr("Folders"), this);
  screenshotsButton_ = new QPushButton(tr("Screenshots"), this);
  recordingsButton_ = new QPushButton(tr("Recordings"), this);
  auto* browseTabGroup = new QButtonGroup(this);
  browseTabGroup->setExclusive(true);
  for (QPushButton* button : {allButton_, favoritesButton_, foldersButton_, screenshotsButton_, recordingsButton_}) {
    button->setObjectName("browseTab");
    button->setCheckable(true);
    browseTabGroup->addButton(button);
    browseTabs->addWidget(button);
  }
  allButton_->setChecked(true);
  browseTabs->addStretch();
  browseSectionLayout->addLayout(browseTabs);
  layout->addWidget(browseSection);

  auto* tools = new QHBoxLayout;
  search_ = new QLineEdit(this);
  search_->setObjectName("mediaSearch");
  search_->setPlaceholderText(tr("Search files"));
  search_->setClearButtonEnabled(true);
  search_->setMinimumWidth(80);
  search_->installEventFilter(this);
  sort_ = new QComboBox(this);
  sort_->setObjectName("mediaSort");
  sort_->addItems({tr("Default"), tr("Name A–Z"), tr("Name Z–A"),
                   tr("Newest"), tr("Oldest")});
  sort_->setToolTip(tr("Sort the current view"));
  tools->addWidget(search_, 1);
  tools->addWidget(sort_);
  layout->addLayout(tools);
  view_ = new MediaList(this);
  filter_ = new MediaFilter(this);
  filter_->setSourceModel(model_);
  filter_->setDynamicSortFilter(true);
  filter_->setFilterRole(PlaylistModel::FavoriteRole);
  view_->setModel(model_);
  view_->setItemDelegate(new PlaylistItemDelegate(
      [this](const QString& path) { return thumbnailForPath(path); }, view_));
  view_->setSelectionMode(QAbstractItemView::SingleSelection);
  view_->setDragDropMode(QAbstractItemView::InternalMove);
  view_->setDefaultDropAction(Qt::MoveAction);
  view_->setDropIndicatorShown(true);
  view_->setContextMenuPolicy(Qt::CustomContextMenu);
  view_->setTextElideMode(Qt::ElideRight);
  view_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  view_->setWrapping(false);
  view_->setUniformItemSizes(true);
  view_->setLayoutMode(QListView::Batched);
  view_->setBatchSize(256);
  view_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  view_->setResizeMode(QListView::Fixed);
  view_->viewport()->installEventFilter(this);
  folderTree_ = new QTreeView(this);
  folderModel_ = new FolderTreeModel(this);
  folderTree_->setModel(folderModel_);
  folderTree_->setHeaderHidden(true);
  folderTree_->setUniformRowHeights(true);
  folderTree_->setAnimated(false);
  folderTree_->setContextMenuPolicy(Qt::CustomContextMenu);
  folderTree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  browserStack_ = new QStackedWidget(this);
  browserStack_->addWidget(view_);
  browserStack_->addWidget(folderTree_);
  layout->addWidget(browserStack_, 1);
  thumbnailLoader_ = new ThumbnailLoader(this);
  connect(thumbnailLoader_, &ThumbnailLoader::thumbnailReady, this,
          [this](const QString& path, const QImage& image) { cacheThumbnail(path, image); },
          Qt::QueuedConnection);
  connect(view_->verticalScrollBar(), &QScrollBar::valueChanged, this,
          [this](int) { requestVisibleThumbnails(); });
  bindModel();
  connect(search_, &QLineEdit::textChanged, this, &PlaylistPanel::updateBrowseView);
  connect(sort_, qOverload<int>(&QComboBox::currentIndexChanged),
          this, &PlaylistPanel::updateBrowseView);
  connect(search_, &QLineEdit::returnPressed, this, [this] {
    if (!filter_->rowCount()) return;
    const int row = filter_->mapToSource(filter_->index(0, 0)).row();
    search_->clearFocus();
    emit playRequested(row);
  });

  const auto makeIconButton = [this](const QString& icon, const QString& tooltip) {
    auto* button = new QPushButton(this);
    button->setObjectName("playlistIconButton");
    button->setIcon(QIcon(icon));
    button->setIconSize(QSize(18, 18));
    button->setToolTip(tooltip);
    button->setCursor(Qt::PointingHandCursor);
    return button;
  };
  auto* actionsRow = new QHBoxLayout;
  actionsRow->setContentsMargins(0, 0, 0, 0);
  actionsRow->setSpacing(8);
  addFilesButton_ = makeIconButton(":/player-icons/add.svg", tr("Add files"));
  addFolderButton_ = makeIconButton(":/player-icons/folder.svg", tr("Add folder"));
  removeButton_ = makeIconButton(":/player-icons/remove.svg", tr("Remove selected"));
  bindSelection(view_->selectionModel());
  bindSelection(folderTree_->selectionModel());
  syncCurrentRow();
  playbackFooter_ = new QWidget(this);
  auto* footer = actionsRow;
  modeButton_ = makeIconButton(":/player-icons/repeat.svg", tr("Playback order"));
  modeButton_->setToolTip(tr("Playback order"));
  auto* modeMenu = new QMenu(modeButton_);
  const QStringList modeNames = {
      tr("Play in order"), tr("Repeat one"), tr("Repeat all"), tr("Shuffle")};
  for (int mode = 0; mode < modeNames.size(); ++mode) {
    QAction* action = modeMenu->addAction(modeNames[mode]);
    action->setData(mode);
    connect(action, &QAction::triggered, this, [this, mode, modeNames] {
      playMode_ = mode;
      modeButton_->setToolTip(modeNames[mode]);
      emit playModeChanged(mode);
    });
  }
  connect(modeButton_, &QPushButton::clicked, this, [this, modeMenu] {
    modeMenu->exec(modeButton_->mapToGlobal(QPoint(0, modeButton_->height())));
  });
  clearButton_ = makeIconButton(":/player-icons/clear.svg", tr("Clear list"));
  footer->addWidget(modeButton_);
  footer->addWidget(addFilesButton_);
  footer->addWidget(addFolderButton_);
  footer->addWidget(removeButton_);
  footer->addWidget(clearButton_);
  playbackFooter_->setLayout(actionsRow);
  layout->addWidget(playbackFooter_);

  connect(close, &QPushButton::clicked, this, &PlaylistPanel::closeRequested);
  connect(videoListButton_, &QPushButton::clicked, this, [this] { emit listModeRequested(false); });
  connect(imageListButton_, &QPushButton::clicked, this, [this] { emit listModeRequested(true); });
  connect(allButton_, &QPushButton::clicked, this, [this] { setBrowseMode(0); });
  connect(favoritesButton_, &QPushButton::clicked, this, [this] { setBrowseMode(1); });
  connect(foldersButton_, &QPushButton::clicked, this, [this] { setBrowseMode(2); });
  connect(screenshotsButton_, &QPushButton::clicked, this, [this] { setBrowseMode(3); });
  connect(recordingsButton_, &QPushButton::clicked, this, [this] { setBrowseMode(4); });
  connect(addFilesButton_, &QPushButton::clicked, this, &PlaylistPanel::addFilesRequested);
  connect(addFolderButton_, &QPushButton::clicked, this, &PlaylistPanel::addFolderRequested);
  connect(removeButton_, &QPushButton::clicked, this, [this] {
    const int row = removableRow();
    if (row >= 0)
      emit removeRequested({model_->index(row)});
  });
  connect(clearButton_, &QPushButton::clicked, this, &PlaylistPanel::clearRequested);
  connect(view_, &QListView::clicked, this, [this](const QModelIndex& index) {
    const QModelIndex source = sourceIndex(index);
    if (!source.isValid()) return;
    if (view_->property("imageList").toBool()) {
      emit playRequested(source.row());
    } else {
      // A video click only prepares its first frame; double-click remains the
      // explicit play gesture.
      emit previewRequested(source.row());
    }
  });
  connect(view_, &QListView::doubleClicked, this,
          [this](const QModelIndex& index) {
            const QModelIndex source = sourceIndex(index);
            if (source.isValid() && !view_->property("imageList").toBool())
              emit playRequested(source.row());
          });
  connect(view_, &QListView::customContextMenuRequested,
          this, &PlaylistPanel::showContextMenu);
  connect(folderTree_, &QTreeView::clicked, this,
          [this](const QModelIndex& index) { openFolderItem(index, imageListActive_); });
  connect(folderTree_, &QTreeView::doubleClicked, this,
          [this](const QModelIndex& index) { openFolderItem(index, true); });
  connect(folderTree_, &QTreeView::customContextMenuRequested, this,
          [this](const QPoint& position) {
            const QModelIndex index = folderTree_->indexAt(position);
            const int row = folderModel_ ? folderModel_->sourceRow(index) : -1;
            if (row < 0) return;
            const QString path = model_->fileAt(row);
            QMenu menu(this);
            menu.addAction(imageListActive_ ? tr("Open") : tr("Play"), this,
                           [this, row] { emit playRequested(row); });
            const bool favorite = model_->isFavorite(row);
            menu.addAction(favorite ? tr("Remove from Favorites") : tr("Add to Favorites"),
                           this, [this, row, favorite] {
                             model_->setFavorite(row, !favorite);
                             emit favoriteChanged();
                             syncCurrentRow();
                           });
            menu.addAction(tr("Copy file path"), this,
                           [path] { QApplication::clipboard()->setText(path); });
            menu.exec(folderTree_->viewport()->mapToGlobal(position));
          });
}

QListView* PlaylistPanel::view() const { return view_; }

void PlaylistPanel::setModel(PlaylistModel* model) {
  if (!model || model_ == model) return;
  disconnect(model_, nullptr, this, nullptr);
  model_ = model;
  filter_->setSourceModel(model_);
  paintedCurrentRow_ = -1;
  bindModel();
  updateBrowseView();
}

void PlaylistPanel::bindModel() {
  const auto changed = [this] {
    if (browseMode_ == 2) rebuildFolderTree();
    syncCurrentRow();
    refreshThumbnails();
    emit browseChanged();
  };
  connect(model_, &QAbstractItemModel::rowsInserted, this, changed);
  connect(model_, &QAbstractItemModel::rowsRemoved, this, changed);
  connect(model_, &QAbstractItemModel::rowsMoved, this, changed);
  connect(model_, &QAbstractItemModel::modelReset, this, changed);
  connect(model_, &QAbstractItemModel::dataChanged, this,
          [changed](const QModelIndex&, const QModelIndex&, const QVector<int>& roles) {
            if (roles.isEmpty() || roles.contains(PlaylistModel::FavoriteRole)) changed();
          });
  connect(model_, &PlaylistModel::currentIndexChanged, this, &PlaylistPanel::syncCurrentRow);
}

void PlaylistPanel::setImageListActive(bool active) {
  // Reapplying the same dynamic property makes Qt restyle and repaint the
  // entire QListView on macOS.  This method is called while changing media,
  // so leave an already configured list untouched.
  if (imageListConfigured_ && imageListActive_ == active) return;
  imageListConfigured_ = true;
  imageListActive_ = active;
  videoListButton_->setChecked(!active);
  imageListButton_->setChecked(active);
  screenshotsButton_->setVisible(active);
  recordingsButton_->setVisible(!active);
  if ((active && browseMode_ == 4) || (!active && browseMode_ == 3)) setBrowseMode(0);
  view_->setProperty("imageList", active);
  // The shared media actions remain available for both lists. Only the video
  // playback-order control is not applicable while browsing images.
  playbackFooter_->show();
  modeButton_->setEnabled(!active);
  modeButton_->setVisible(!active);
  if (active) refreshThumbnails();
}

void PlaylistPanel::refreshThumbnails() {
  // On macOS the restored native window, QSplitter and QListView can finish
  // their first layout in separate event-loop turns.  Retry across that short
  // startup window so the first visible rows are requested without a scroll.
  // Requests are deduplicated by ThumbnailLoader, and each pass only covers
  // the viewport plus the small prefetch margin.
  constexpr int kRefreshDelaysMs[] = {0, 50, 150, 400, 1000};
  for (const int delay : kRefreshDelaysMs)
    QTimer::singleShot(delay, this, &PlaylistPanel::requestVisibleThumbnails);
}

void PlaylistPanel::syncCurrentRow() {
  if (!model_) return;
  const int currentRow = model_->currentIndex();
  // Updating indexes directly repaints only these two delegate rectangles.
  // QAbstractItemModel::dataChanged causes QListView to invalidate its full
  // batched viewport on macOS, despite a role-specific notification.
  if (browseMode_ == 2) {
    const auto current = folderModel_->forRow(currentRow);
    if (current.isValid()) folderTree_->setCurrentIndex(current);
    else folderTree_->clearSelection();
  } else {
    const auto previous = visibleIndex(paintedCurrentRow_);
    const auto current = visibleIndex(currentRow);
    if (previous.isValid()) view_->update(previous);
    if (current.isValid()) view_->update(current);
    if (current != view_->currentIndex()) {
      if (current.isValid()) view_->selectionModel()->setCurrentIndex(
          current, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      else view_->selectionModel()->clear();
    }
  }
  paintedCurrentRow_ = currentRow;
  if (removeButton_) removeButton_->setEnabled(removableRow() >= 0);
}

void PlaylistPanel::bindSelection(QItemSelectionModel* selection) {
  connect(selection, &QItemSelectionModel::selectionChanged, removeButton_, [this] {
    removeButton_->setEnabled(removableRow() >= 0);
  });
}

int PlaylistPanel::removableRow() const {
  if (!model_) return -1;
  auto* selection = browseMode_ == 2 ? folderTree_->selectionModel() : view_->selectionModel();
  const auto rows = selection ? selection->selectedRows() : QModelIndexList();
  if (rows.size() != 1) return -1;
  if (browseMode_ == 2) return folderModel_->sourceRow(rows.first());
  const auto source = sourceIndex(rows.first());
  return source.isValid() && source.model() == model_ ? source.row() : -1;
}

QModelIndex PlaylistPanel::visibleIndex(int row) const {
  if (row < 0 || row >= model_->rowCount()) return {};
  const auto source = model_->index(row);
  return view_->model() == filter_ ? filter_->mapFromSource(source) : source;
}

QModelIndex PlaylistPanel::sourceIndex(const QModelIndex& viewIndex) const {
  if (!viewIndex.isValid()) return {};
  return viewIndex.model() == filter_ ? filter_->mapToSource(viewIndex) : viewIndex;
}

int PlaylistPanel::browseCount() const {
  if (browseMode_ == 2) {
    const auto folder = folderModel_->folderForRow(model_->currentIndex());
    return folder.isValid() ? folderModel_->rowCount(folder) : 0;
  }
  return view_->model()->rowCount();
}

int PlaylistPanel::browsePosition(int row) const {
  if (browseMode_ == 2) return folderModel_->forRow(row).row();
  return visibleIndex(row).row();
}

int PlaylistPanel::sourceRowAt(int position) const {
  if (position < 0 || position >= browseCount()) return -1;
  if (browseMode_ == 2) {
    const auto folder = folderModel_->folderForRow(model_->currentIndex());
    return folderModel_->sourceRow(folderModel_->index(position, 0, folder));
  }
  return sourceIndex(view_->model()->index(position, 0)).row();
}

void PlaylistPanel::focusSearch() {
  search_->setFocus();
  search_->selectAll();
}

void PlaylistPanel::revealFile(const QString& file) {
  const int row = model_->indexOf(file);
  if (row < 0 || browsePosition(row) >= 0) return;
  search_->clear();
  if (browsePosition(row) < 0) setBrowseMode(0);
}

void PlaylistPanel::setBrowseMode(int mode) {
  mode = std::clamp(mode, 0, 4);
  if (mode == 3 && !imageListActive_) mode = 0;
  if (mode == 4 && imageListActive_) mode = 0;
  browseMode_ = mode;
  allButton_->setChecked(mode == 0);
  favoritesButton_->setChecked(mode == 1);
  foldersButton_->setChecked(mode == 2);
  screenshotsButton_->setChecked(mode == 3);
  recordingsButton_->setChecked(mode == 4);
  updateBrowseView();
}

void PlaylistPanel::updateBrowseView() {
  filter_->configure(browseMode_, search_->text(), sort_->currentIndex(),
                     browseMode_ == 3 ? screenshotDirectory_ : recordingDirectory_,
                     captureDirectories_);
  const bool unfiltered = browseMode_ == 0 && search_->text().trimmed().isEmpty();
  const bool manual = unfiltered && sort_->currentIndex() == 0;
  clearButton_->setEnabled(unfiltered);
  clearButton_->setToolTip(unfiltered ? tr("Clear list") : tr("Only available in the full list"));
  if (browseMode_ == 2) {
    rebuildFolderTree();
    browserStack_->setCurrentWidget(folderTree_);
  } else {
    auto* display = manual ? static_cast<QAbstractItemModel*>(model_) : filter_;
    if (view_->model() != display) {
      // This view owns its selection model. QAbstractItemView::setModel
      // leaves the previous one alive, which would accumulate on searches.
      auto* previous = view_->selectionModel();
      view_->setModel(display);
      if (previous) previous->deleteLater();
      bindSelection(view_->selectionModel());
    }
    view_->setDragDropMode(manual ? QAbstractItemView::InternalMove : QAbstractItemView::NoDragDrop);
    browserStack_->setCurrentWidget(view_);
    folderModel_->rebuild(nullptr);
    refreshThumbnails();
  }
  syncCurrentRow();
  emit browseChanged();
}

void PlaylistPanel::setScreenshotDirectory(const QString& directory) {
  screenshotDirectory_ = directory;
  if (browseMode_ == 3) updateBrowseView();
}

void PlaylistPanel::setRecordingDirectory(const QString& directory) {
  recordingDirectory_ = directory;
  if (browseMode_ == 4) updateBrowseView();
}

void PlaylistPanel::setCaptureDirectories(const QStringList& directories) {
  captureDirectories_ = directories;
  if (browseMode_ == 3 || browseMode_ == 4) updateBrowseView();
}

void PlaylistPanel::rebuildFolderTree() {
  if (!folderModel_ || !model_ || browseMode_ != 2) return;
  folderModel_->rebuild(model_, filter_);
  if (!search_->text().isEmpty()) folderTree_->expandAll();
  const auto current = folderModel_->forRow(model_->currentIndex());
  if (current.isValid()) folderTree_->expand(current.parent());
}

void PlaylistPanel::openFolderItem(const QModelIndex& index, bool play) {
  if (!index.isValid() || !model_ || !folderModel_) return;
  const int row = folderModel_->sourceRow(index);
  if (row < 0) return;
  if (imageListActive_ || play) emit playRequested(row);
  else emit previewRequested(row);
}

bool PlaylistPanel::event(QEvent* event) {
  const bool result = QWidget::event(event);
  if (event->type() == QEvent::Show || event->type() == QEvent::Resize) {
    refreshThumbnails();
  }
  return result;
}

bool PlaylistPanel::eventFilter(QObject* watched, QEvent* event) {
  if (watched == search_ && event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    search_->clear();
    search_->clearFocus();
    return true;
  }
  if (watched == view_->viewport() &&
      (event->type() == QEvent::Show || event->type() == QEvent::Resize ||
       event->type() == QEvent::LayoutRequest)) {
    // The viewport receives its usable height after the panel itself becomes
    // visible. This is the first point at which indexAt() can determine the
    // visible rows, so request thumbnails here rather than waiting for scroll.
    refreshThumbnails();
  }
  return QWidget::eventFilter(watched, event);
}

void PlaylistPanel::requestVisibleThumbnails() {
  QAbstractItemModel* visibleModel = view_->model();
  if (!thumbnailLoader_ || !view_->isVisible() || browseMode_ == 2 ||
      !visibleModel || visibleModel->rowCount() == 0 ||
      view_->viewport()->height() <= 0) return;
  const QModelIndex firstIndex = view_->indexAt(QPoint(1, 1));
  const QModelIndex lastIndex = view_->indexAt(QPoint(1, view_->viewport()->height() - 1));
  const int first = firstIndex.isValid() ? firstIndex.row() : 0;
  const int last = lastIndex.isValid() ? lastIndex.row() : first + 12;
  constexpr int kPrefetchRows = 10;
  const int start = std::max(0, first - kPrefetchRows);
  const int end = std::min(visibleModel->rowCount() - 1, last + kPrefetchRows);
  for (int row = start; row <= end; ++row) {
    const QString path = visibleModel->index(row, 0)
                             .data(PlaylistModel::FilePathRole).toString();
    if (!thumbnails_.contains(path) && !unavailableThumbnails_.contains(path))
      thumbnailLoader_->request(path);
  }
}

QPixmap PlaylistPanel::thumbnailForPath(const QString& path) const {
  return thumbnails_.value(path);
}

void PlaylistPanel::cacheThumbnail(const QString& path, const QImage& image) {
  if (image.isNull()) {
    unavailableThumbnails_.insert(path);
  } else {
    thumbnails_.insert(path, QPixmap::fromImage(image));
    thumbnailLru_.removeAll(path);
    thumbnailLru_.append(path);
    constexpr int kMaximumThumbnails = 300;
    while (thumbnailLru_.size() > kMaximumThumbnails) {
      thumbnails_.remove(thumbnailLru_.takeFirst());
    }
  }
  const int row = model_->indexOf(path);
  if (row >= 0) {
    const QModelIndex index = visibleIndex(row);
    if (index.isValid()) view_->update(index);
  }
}

void PlaylistPanel::setPlayMode(int mode) {
  static const char* names[] = {
      QT_TR_NOOP("Play in order"), QT_TR_NOOP("Repeat one"),
      QT_TR_NOOP("Repeat all"), QT_TR_NOOP("Shuffle")};
  playMode_ = std::clamp(mode, 0, 3);
  modeButton_->setToolTip(tr(names[playMode_]));
}

int PlaylistPanel::playMode() const { return playMode_; }

void PlaylistPanel::scrollToCurrent() {
  const int row = model_->currentIndex();
  if (browseMode_ == 2) {
    const auto index = folderModel_->forRow(row);
    if (index.isValid()) {
      folderTree_->expand(index.parent());
      folderTree_->scrollTo(index);
    }
    return;
  }
  if (row >= 0) {
    const QModelIndex index = visibleIndex(row);
    if (!index.isValid()) return;
    // QListView's EnsureVisible also adjusts partially visible rows.  In
    // particular, selecting the final row can therefore make the list jump.
    // Keep the user's scroll position unless the row is wholly outside it.
    const QRect itemRect = view_->visualRect(index);
    const QRect viewportRect = view_->viewport()->rect();
    if (!itemRect.isValid() || itemRect.bottom() < viewportRect.top() ||
        itemRect.top() > viewportRect.bottom()) {
      view_->scrollTo(index, QAbstractItemView::EnsureVisible);
    }
  }
}

void PlaylistPanel::showContextMenu(const QPoint& position) {
  const QPersistentModelIndex index = sourceIndex(view_->indexAt(position));
  if (!index.isValid()) return;
  QMenu menu(this);
  menu.addAction(imageListActive_ ? tr("Open") : tr("Play"), this, [this, index] { emit playRequested(index.row()); });
  const bool favorite = model_->isFavorite(index.row());
  menu.addAction(favorite ? tr("Remove from Favorites") : tr("Add to Favorites"),
                 this, [this, index, favorite] {
                   model_->setFavorite(index.row(), !favorite);
                   emit favoriteChanged();
                 });
  menu.addAction(tr("Remove"), this, [this, index] { emit removeRequested({index}); });
  menu.addAction(tr("Copy file path"), this, [this, index] {
    QApplication::clipboard()->setText(
        model_->data(index, PlaylistModel::FilePathRole).toString());
  });
  menu.addSeparator();
  menu.addAction(tr("Show in folder"), this, [this, index] {
    const QString path = model_->data(index, PlaylistModel::FilePathRole).toString();
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
  });
  menu.exec(view_->viewport()->mapToGlobal(position));
}
