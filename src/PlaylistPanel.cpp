#include "PlaylistPanel.h"

#include "PlaylistModel.h"
#include "ThumbnailLoader.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QDesktopServices>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QScrollBar>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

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
    const QString fileName = QFileInfo(
        index.data(PlaylistModel::FilePathRole).toString()).fileName();
    const QString title = (current ? QStringLiteral("▶  ") : QString()) + fileName;

    if (imageList) {
      const QRect thumbRect(content.left(), content.top(), 48, 48);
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
        painter->drawText(thumbRect, Qt::AlignCenter, QStringLiteral("▧"));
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
    const int availableWidth = std::max(0, view->viewport()->width() - 30);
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
  setMinimumWidth(260);
  setMaximumWidth(360);
  setStyleSheet(
      "#playlistPanel { background: #17181c; border-left: 1px solid #2b2d34; }"
      "#playlistTitle { color: #f4f4f5; font-size: 15px; font-weight: 600; }"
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
      "QPushButton#playlistIconButton { border-radius: 16px; min-width: 32px; max-width: 32px;"
      " min-height: 32px; max-height: 32px; padding: 0; }"
      "QPushButton#playlistCloseButton { background: transparent; padding: 0; }"
      "QPushButton#playlistCloseButton:hover { background: rgba(255,255,255,28); }");

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(8);
  auto* header = new QHBoxLayout;
  title_ = new QLabel(tr("Media list"), this);
  title_->setObjectName("playlistTitle");
  auto* close = new QPushButton(this);
  close->setObjectName("playlistCloseButton");
  close->setIcon(QIcon(":/player-icons/close.svg"));
  close->setIconSize(QSize(18, 18));
  close->setToolTip(tr("Close playlist"));
  close->setFixedSize(28, 28);
  header->addWidget(title_, 1);
  header->addWidget(close);
  layout->addLayout(header);

  auto* tabs = new QHBoxLayout;
  videoListButton_ = new QPushButton(tr("Videos"), this);
  imageListButton_ = new QPushButton(tr("Images"), this);
  videoListButton_->setCheckable(true);
  imageListButton_->setCheckable(true);
  tabs->addWidget(videoListButton_);
  tabs->addWidget(imageListButton_);
  layout->addLayout(tabs);

  view_ = new QListView(this);
  view_->setModel(model_);
  view_->setItemDelegate(new PlaylistItemDelegate(
      [this](const QString& path) { return thumbnailForPath(path); }, view_));
  // A playlist has exactly one active media item.  Native QListView selection
  // is unnecessary and on macOS can flash the complete viewport when the
  // selected index changes. The delegate paints PlaylistModel::CurrentRole.
  view_->setSelectionMode(QAbstractItemView::NoSelection);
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
  layout->addWidget(view_, 1);
  thumbnailLoader_ = new ThumbnailLoader(this);
  connect(thumbnailLoader_, &ThumbnailLoader::thumbnailReady, this,
          [this](const QString& path, const QImage& image) { cacheThumbnail(path, image); },
          Qt::QueuedConnection);
  connect(view_->verticalScrollBar(), &QScrollBar::valueChanged, this,
          [this](int) { requestVisibleThumbnails(); });
  connect(model_, &QAbstractItemModel::rowsInserted, this,
          [this] {
            refreshThumbnails();
          });
  connect(model_, &QAbstractItemModel::modelReset, this,
          [this] {
            refreshThumbnails();
          });
  connect(model_, &PlaylistModel::currentIndexChanged, this,
          [this] { syncCurrentRow(); });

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
  connect(addFilesButton_, &QPushButton::clicked, this, &PlaylistPanel::addFilesRequested);
  connect(addFolderButton_, &QPushButton::clicked, this, &PlaylistPanel::addFolderRequested);
  connect(removeButton_, &QPushButton::clicked, this, [this] {
    const int row = model_ ? model_->currentIndex() : -1;
    if (row >= 0) emit removeRequested({model_->index(row)});
  });
  connect(clearButton_, &QPushButton::clicked, this, &PlaylistPanel::clearRequested);
  connect(view_, &QListView::clicked, this, [this](const QModelIndex& index) {
    if (!index.isValid()) return;
    if (view_->property("imageList").toBool()) {
      emit playRequested(index.row());
    } else {
      // A video click only prepares its first frame; double-click remains the
      // explicit play gesture.
      emit previewRequested(index.row());
    }
  });
  connect(view_, &QListView::doubleClicked, this,
          [this](const QModelIndex& index) {
            if (index.isValid() && !view_->property("imageList").toBool())
              emit playRequested(index.row());
          });
  connect(view_, &QListView::customContextMenuRequested,
          this, &PlaylistPanel::showContextMenu);
}

QListView* PlaylistPanel::view() const { return view_; }

void PlaylistPanel::setModel(PlaylistModel* model) {
  if (!model || model_ == model) return;
  model_ = model;
  view_->setModel(model_);
  paintedCurrentRow_ = -1;
  connect(model_, &QAbstractItemModel::rowsInserted, this,
          [this] {
            refreshThumbnails();
          });
  connect(model_, &QAbstractItemModel::modelReset, this,
          [this] {
            refreshThumbnails();
          });
  connect(model_, &PlaylistModel::currentIndexChanged, this,
          [this] { syncCurrentRow(); });
  syncCurrentRow();
  refreshThumbnails();
}

void PlaylistPanel::setImageListActive(bool active) {
  // Reapplying the same dynamic property makes Qt restyle and repaint the
  // entire QListView on macOS.  This method is called while changing media,
  // so leave an already configured list untouched.
  if (imageListConfigured_ && imageListActive_ == active) return;
  imageListConfigured_ = true;
  imageListActive_ = active;
  title_->setText(active ? tr("Image list") : tr("Video playlist"));
  videoListButton_->setChecked(!active);
  imageListButton_->setChecked(active);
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
  if (paintedCurrentRow_ >= 0) view_->update(model_->index(paintedCurrentRow_));
  if (currentRow >= 0) view_->update(model_->index(currentRow));
  paintedCurrentRow_ = currentRow;
}

bool PlaylistPanel::event(QEvent* event) {
  const bool result = QWidget::event(event);
  if (event->type() == QEvent::Show || event->type() == QEvent::Resize) {
    refreshThumbnails();
  }
  return result;
}

bool PlaylistPanel::eventFilter(QObject* watched, QEvent* event) {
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
  if (!thumbnailLoader_ || !view_->property("imageList").toBool() || !model_ ||
      model_->rowCount() == 0 || view_->viewport()->height() <= 0) return;
  const QModelIndex firstIndex = view_->indexAt(QPoint(1, 1));
  const QModelIndex lastIndex = view_->indexAt(QPoint(1, view_->viewport()->height() - 1));
  const int first = firstIndex.isValid() ? firstIndex.row() : 0;
  const int last = lastIndex.isValid() ? lastIndex.row() : first + 12;
  constexpr int kPrefetchRows = 10;
  const int start = std::max(0, first - kPrefetchRows);
  const int end = std::min(model_->rowCount() - 1, last + kPrefetchRows);
  for (int row = start; row <= end; ++row) {
    const QString path = model_->fileAt(row);
    if (!thumbnails_.contains(path) && !unavailableThumbnails_.contains(path))
      thumbnailLoader_->request(path);
  }
}

QPixmap PlaylistPanel::thumbnailForPath(const QString& path) const {
  return thumbnails_.value(path);
}

void PlaylistPanel::cacheThumbnail(const QString& path, const QImage& image) {
  if (!view_->property("imageList").toBool()) return;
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
  if (row >= 0) view_->update(model_->index(row));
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
  if (row >= 0) {
    const QModelIndex index = model_->index(row);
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
  const QModelIndex index = view_->indexAt(position);
  if (!index.isValid()) return;
  QMenu menu(this);
  menu.addAction(tr("Play"), this, [this, index] { emit playRequested(index.row()); });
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
