#include "FileSearchDialog.h"

#include "AppItemView.h"
#include "AppMenu.h"
#include "AppSettings.h"
#include "PlaylistModel.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QTableView>
#include <QTextLayout>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <limits>

using FileSearch::Column;
using FileSearch::Kind;
namespace {
QString kindTitle(Kind k) {
  switch (k) {
    case Kind::Folder: return FileSearchDialog::tr("Folders");
    case Kind::Video: return FileSearchDialog::tr("Videos");
    case Kind::Image: return FileSearchDialog::tr("Images");
    case Kind::Audio: return FileSearchDialog::tr("Audio");
    case Kind::Document: return FileSearchDialog::tr("Documents");
    case Kind::Archive: return FileSearchDialog::tr("Archives");
    default: return FileSearchDialog::tr("All");
  }
}

QString wholeDisk() {
#ifdef Q_OS_WIN
  return FileSearchDialog::tr("Local drives");
#else
  return FileSearchDialog::tr("Startup disk");
#endif
}

QString keyText(const char* keys) {
  return QKeySequence(keys).toString(QKeySequence::NativeText);
}

const QLocale& sizeLocale() {
  static const QLocale locale(AppSettings::activeLanguage() == AppSettings::Language::SimplifiedChinese
                                  ? QLocale::Chinese : QLocale::English);
  return locale;
}

// Avoid native file-icon requests here. Many shell extensions do synchronous
// disk I/O, and scrolling a list of millions must not touch file contents.
void glyph(QPainter& p, Kind kind, const QPoint& origin) {
  p.save();
  p.translate(origin);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  if (kind == Kind::Folder) {
    QPainterPath folder;
    folder.addRoundedRect(QRectF(0, 3, 9, 9), 2, 2);
    folder.addRoundedRect(QRectF(0, 5, 20, 13), 2, 2);
    folder.setFillRule(Qt::WindingFill);
    p.fillPath(folder, QColor("#cc943b"));
    p.setBrush(QColor("#ffd07c"));
    p.drawRoundedRect(QRectF(0, 7, 20, 11), 2, 2);
  } else {
    const auto color = kind == Kind::Video ? "#bc9aff" : kind == Kind::Image ? "#6dd9b8" :
                       kind == Kind::Audio ? "#ff95b2" : kind == Kind::Document ? "#83bfff" :
                       kind == Kind::Archive ? "#efa575" : "#a5b2cb";
    p.setBrush(QColor(color));
    const QColor ink("#232a3f");
    p.drawRoundedRect(QRectF(2, 1, 16, 18), 3, 3);
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (kind == Kind::Video) {
      p.setBrush(ink);
      p.drawPolygon(QPolygonF() << QPointF(8, 6.5) << QPointF(13.5, 10) << QPointF(8, 13.5));
    } else if (kind == Kind::Image) {
      p.drawEllipse(QPoint(13, 6), 1, 1);
      p.drawPolyline(QPolygon() << QPoint(5, 13) << QPoint(8, 9) << QPoint(12, 13) << QPoint(15, 10));
    } else if (kind == Kind::Audio) {
      p.drawLine(10, 5, 10, 13);
      p.drawLine(10, 5, 14, 6);
      p.setBrush(ink);
      p.drawEllipse(QPoint(8, 13), 2, 2);
    } else if (kind == Kind::Archive) {
      for (int y = 4; y <= 14; y += 3) p.drawLine(9, y, 11, y);
    } else {
      p.drawLine(6, 7, 14, 7);
      p.drawLine(6, 10, 14, 10);
      p.drawLine(6, 13, 11, 13);
    }
  }
  p.restore();
}

class NameDelegate final : public AppItemView::TableDelegate {
 public:
  explicit NameDelegate(FileSearchEngine* engine, QObject* parent)
      : TableDelegate(parent), engine_(engine) {}
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& i) const override {
    return {option.fontMetrics.horizontalAdvance(i.data().toString()) + 54, 35};
  }
  void paintContents(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& i) const override {
    p->save();
    p->setClipRect(option.rect, Qt::IntersectClip);
    const auto rect = option.rect;
    const auto kind = Kind(i.data(Qt::UserRole).toInt());
    glyph(*p, kind, {rect.left() + 15, rect.center().y() - 10});
    const auto text = option.fontMetrics.elidedText(i.data().toString(), Qt::ElideMiddle,
                                                    std::max(0, rect.width() - 54));
    p->setPen(QColor("#eef2ff"));
    QTextLayout line(text, option.font);
    QVector<QTextLayout::FormatRange> formats;
    for (const auto& word : engine_->query().highlights) {
      const int pos = int(text.indexOf(word, 0, Qt::CaseInsensitive));
      if (pos < 0) continue;
      QTextCharFormat accent;
      accent.setForeground(QColor("#acddff"));
      accent.setBackground(QColor("#33558a"));
      formats.push_back({pos, int(word.size()), accent});
    }
    line.setFormats(formats);
    line.beginLayout();
    auto segment = line.createLine();
    if (segment.isValid()) segment.setLineWidth(rect.width());
    line.endLayout();
    line.draw(p, {qreal(rect.left() + 44), rect.y() + (rect.height() - line.boundingRect().height()) / 2});
    p->restore();
  }

 private:
  FileSearchEngine* engine_;
};
}  // namespace

class FileResults final : public QAbstractTableModel {
 public:
  static constexpr int pageSize = 512;
  explicit FileResults(FileSearchEngine* engine, QObject* parent)
      : QAbstractTableModel(parent), engine_(engine) {
    connect(engine, &FileSearchEngine::detailsChanged, this, [this](int first, int last) {
      first = std::max(first - first_, 0);
      last = std::min(last - first_, visible_ - 1);
      if (first > last) return;
      emit dataChanged(index(first, int(Column::Size)), index(last, columnCount() - 1),
                       {Qt::DisplayRole});
    });
  }
  int total() const { return total_; }
  int first() const { return first_; }
  bool windowed() const { return total_ > 2 * pageSize; }
  // The Qt header and accessibility tree also see rowCount(). Never expose
  // a multi-million-row prefix just to follow a selected file through a sort.
  void reload(bool keep, int row, int top) {
    const int total = int(std::min<size_t>(engine_->result().count, std::numeric_limits<int>::max()));
    const bool reuse = windowed() && total > 2 * pageSize;
    if (!reuse) beginResetModel();
    total_ = total;
    first_ = windowed() ? windowStart(top) : 0;
    visible_ = windowed() ? pageSize :
        std::min(total_, std::max({keep ? visible_ : 0, pageSize, row + 1}));
    cached_ = -1;
    path_.clear();
    if (reuse) emit dataChanged(index(0, 0), index(visible_ - 1, columnCount() - 1));
    else endResetModel();
  }
  void moveWindow(int top, int rows) {
    if (top >= first_ && top - first_ < visible_ - rows) return;
    const int first = windowStart(top);
    if (first_ == first) return;
    first_ = first;
    cached_ = -1;
    engine_->cancelPendingDetails();
    emit dataChanged(index(0, 0), index(visible_ - 1, columnCount() - 1));
  }
  int columnCount(const QModelIndex& = {}) const override { return int(Column::Count); }
  void sort(int column, Qt::SortOrder order) override {
    if (column >= -1 && column < columnCount()) engine_->sort(Column(column), order);
  }
  int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : visible_; }
  bool canFetchMore(const QModelIndex& parent) const override {
    return !parent.isValid() && !windowed() && visible_ < total_;
  }
  void fetchMore(const QModelIndex& parent) override {
    if (!canFetchMore(parent)) return;
    const int next = std::min(visible_ + pageSize, total_);
    beginInsertRows({}, visible_, next - 1);
    visible_ = next;
    endInsertRows();
  }
  QVariant headerData(int column, Qt::Orientation orientation, int role) const override {
    if (orientation != Qt::Horizontal) return {};
    if (role == Qt::ToolTipRole)
      return FileSearchDialog::tr("Click to sort. Right-click to choose columns.");
    if (role == Qt::TextAlignmentRole && column == int(Column::Size))
      return int(Qt::AlignRight | Qt::AlignVCenter);
    if (role != Qt::DisplayRole) return {};
    switch (Column(column)) {
      case Column::Name: return FileSearchDialog::tr("Name");
      case Column::Location: return FileSearchDialog::tr("Location");
      case Column::Size: return FileSearchDialog::tr("Size");
      case Column::Extension: return FileSearchDialog::tr("Extension");
      case Column::Type: return FileSearchDialog::tr("Type");
      case Column::Modified: return FileSearchDialog::tr("Date modified");
      case Column::Created: return FileSearchDialog::tr("Date created");
      case Column::Accessed: return FileSearchDialog::tr("Date accessed");
      case Column::Attributes: return FileSearchDialog::tr("Attributes");
      default: return {};
    }
  }
  QVariant data(const QModelIndex& index, int role) const override {
    const auto column = Column(index.column());
    if (role == Qt::TextAlignmentRole && column == Column::Size)
      return int(Qt::AlignRight | Qt::AlignVCenter);
    if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole &&
        role != Qt::UserRole && role != Qt::UserRole + 1)) return {};
    if (cached_ != index.row()) {
      const auto item = engine_->result().item(size_t(first_ + index.row()));
      path_ = FileSearch::displayPath(item.path);
      kind_ = item.kind;
      cached_ = index.row();
    }
    if (role == Qt::UserRole) return int(kind_);
    if (role == Qt::UserRole + 1) return path_;
    if (role == Qt::ToolTipRole) return QDir::toNativeSeparators(path_);
    if (path_.isEmpty()) return {};
    if (column == Column::Name)
      return QFileInfo(path_).fileName().normalized(QString::NormalizationForm_C);
    if (column == Column::Location) return QDir::toNativeSeparators(QFileInfo(path_).path());
    if (column == Column::Type) return FileSearch::typeName(kind_);
    if (column == Column::Extension)
      return kind_ == Kind::Folder ? QString() : QFileInfo(path_).suffix();
    if (column == Column::Size && kind_ == Kind::Folder) return {};
    const auto* details = engine_->details(first_ + index.row());
    if (!details) return QStringLiteral("…");
    if (column == Column::Attributes) return details->attributes;
    const auto value = details->value(column);
    if (value == FileSearch::Details::unknown) return QStringLiteral("—");
    if (column == Column::Size)
      return sizeLocale().formattedDataSize(value, 1, QLocale::DataSizeTraditionalFormat);
    return QDateTime::fromMSecsSinceEpoch(value).toString("yyyy/M/d HH:mm");
  }
  Qt::ItemFlags flags(const QModelIndex& index) const override {
    return QAbstractTableModel::flags(index) | Qt::ItemIsDragEnabled;
  }
  QStringList mimeTypes() const override { return {QStringLiteral("text/uri-list")}; }
  QMimeData* mimeData(const QModelIndexList& indexes) const override {
    auto* data = new QMimeData;
    QList<QUrl> urls;
    for (const auto& index : indexes) {
      if (index.column()) continue;
      const auto path = index.data(Qt::UserRole + 1).toString();
      if (!path.isEmpty()) urls << QUrl::fromLocalFile(path);
    }
    data->setUrls(urls);
    return data;
  }

 private:
  int windowStart(int top) const {
    return std::clamp(top - pageSize / 4, 0, total_ - pageSize);
  }
  FileSearchEngine* engine_;
  int total_ = 0;
  int first_ = 0;
  int visible_ = 0;
  mutable int cached_ = -1;
  mutable Kind kind_ = Kind::Other;
  mutable QString path_;
};

FileSearchDialog::FileSearchDialog(QString cacheDirectory)
    : CommonDialog(Mode::Window), engine_(nullptr, std::move(cacheDirectory)) {
  const QSettings settings;
  persist_ = settings.value("fileSearch/persist", true).toBool();
  if (persist_) folder_ = settings.value("fileSearch/folder").toString();
  volume_ = settings.value("fileSearch/volume", false).toBool();
  setObjectName("fileSearch");
  setWindowTitle(tr("File search — AsterViewX"));
  setMinimumSize(680, 390);
  auto size = QSize(930, 617);
  if (auto* screen = QGuiApplication::primaryScreen())
    size = size.boundedTo(screen->availableGeometry().size() - QSize(30, 50));
  resize(size);

  auto* outer = contentLayout();
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);
  auto* tools = new QHBoxLayout;
  tools->setContentsMargins(18, 18, 18, 0);
  tools->setSpacing(10);
  auto button = [this](const QString& label, const char* id) {
    auto* b = new QPushButton(label, this);
    b->setAutoDefault(false);
    b->setObjectName(id);
    b->setCursor(Qt::PointingHandCursor);
    return b;
  };
  search_ = new QLineEdit(this);
  search_->setObjectName("fileQuery");
  search_->setAccessibleName(tr("Search by file name"));
  search_->setPlaceholderText(tr("Search files and folders…"));
  search_->setClearButtonEnabled(true);
  search_->addAction(QIcon(":/player-icons/search.svg"), QLineEdit::LeadingPosition);
  search_->installEventFilter(this);
  scope_ = button(wholeDisk(), "fileScope");
  scope_->setIcon(QIcon(":/player-icons/folder.svg"));
  scope_->setToolTip(tr("Choose search location"));
  scope_->setMenu(new AppMenu(scope_));
  updateScopeLabel();
  refresh_ = button({}, "refreshFiles");
  refresh_->setIconSize({19, 19});
  tools->addWidget(search_, 1);
  tools->addWidget(scope_);
  tools->addWidget(refresh_);
  outer->addLayout(tools);

  auto* bar = new QHBoxLayout;
  bar->setContentsMargins(18, 10, 18, 10);
  bar->setSpacing(3);
  filters_ = new QButtonGroup(this);
  for (Kind k : {Kind::All, Kind::Folder, Kind::Video, Kind::Image, Kind::Audio,
                 Kind::Document, Kind::Archive}) {
    auto* b = button(kindTitle(k), "fileFilter");
    b->setCheckable(true);
    filters_->addButton(b, int(k));
    b->setChecked(k == Kind::All);
    connect(b, &QPushButton::clicked, this, [this] {
      search();
      search_->setFocus();
    });
    bar->addWidget(b);
  }
  bar->addStretch();
  auto* tips = button("?", "fileTips");
  tips->setAccessibleName(tr("Search examples"));
  tips->setToolTip(tr("Search examples"));
  bar->addWidget(tips);
  outer->addLayout(bar);

  progress_ = new QLabel(this);
  progress_->setObjectName("fileProgress");
  progress_->setFixedHeight(2);
  outer->addWidget(progress_);
  results_ = new FileResults(&engine_, this);
  auto* table = new AppItemView::TableView(this);
  table_ = table;
  table_->setObjectName("fileResults");
  table_->setAccessibleName(tr("Search results"));
  table_->setModel(results_);
  // Leave a third each for names and paths even with a scrollbar at minimum width.
  table->setupColumns({{"name", 0, true, true}, {"location", 0}, {"size", 86},
                       {"extension", 104, false}, {"type", 100, false}, {"modified", 128},
                       {"created", 128, false}, {"accessed", 128, false}, {"attributes", 104, false}});
  table_->setFrameShape(QFrame::NoFrame);
  table_->setWordWrap(false);
  table_->setTextElideMode(Qt::ElideMiddle);
  table_->setSelectionMode(QAbstractItemView::SingleSelection);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setDragEnabled(true);
  table_->setDragDropMode(QAbstractItemView::DragOnly);
  table_->setDefaultDropAction(Qt::CopyAction);
  table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  table_->verticalHeader()->setDefaultSectionSize(35);
  table_->setItemDelegateForColumn(0, new NameDelegate(&engine_, table_));
  table_->setContextMenuPolicy(Qt::CustomContextMenu);
  table_->installEventFilter(this);
  // The public scrollbar addresses the full result in rows. Qt's own pixel
  // scrollbar only positions the viewport inside the bounded model.
  auto* area = new QHBoxLayout;
  area->setSpacing(0);
  area->addWidget(table_, 1);
  fullScroll_ = new QScrollBar(Qt::Vertical, this);
  fullScroll_->setObjectName("fileScroll");
  fullScroll_->setAccessibleName(table_->accessibleName());
  fullScroll_->hide();
  area->addWidget(fullScroll_);
  outer->addLayout(area, 1);
  connect(fullScroll_, &QScrollBar::valueChanged, this, &FileSearchDialog::showWindow);
  table_->viewport()->installEventFilter(this);

  // Leave the header available while indexing and when there are no matches.
  auto* overlay = new QVBoxLayout(table_->viewport());
  overlay->setContentsMargins(0, 0, 0, 0);
  auto* empty = empty_ = new QWidget(table_->viewport());
  empty->setAttribute(Qt::WA_TransparentForMouseEvents);
  auto* center = new QVBoxLayout(empty);
  auto* glass = new QLabel(empty);
  glass->setPixmap(QIcon(":/player-icons/search.svg").pixmap(42, 42));
  message_ = new QLabel(empty);
  message_->setObjectName("fileMessage");
  hint_ = new QLabel(empty);
  hint_->setObjectName("fileHint");
  center->setSpacing(9);
  center->addStretch();
  center->addWidget(glass, 0, Qt::AlignCenter);
  center->addWidget(message_, 0, Qt::AlignCenter);
  center->addWidget(hint_, 0, Qt::AlignCenter);
  center->addStretch();
  overlay->addWidget(empty);

  auto* bottom = new QHBoxLayout;
  bottom->setContentsMargins(18, 11, 18, 11);
  bottom->setSpacing(8);
  summary_ = new QLabel(this);
  summary_->setObjectName("fileSummary");
  summary_->setMinimumWidth(0);
  summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  bottom->addWidget(summary_, 1);
  copy_ = button(tr("Copy path"), "fileCopy");
  copy_->setToolTip(tr("Copy path") + " (" + keyText("Ctrl+Shift+C") + ")");
#ifdef Q_OS_MACOS
  reveal_ = button(tr("Show in Finder"), "fileReveal");
#else
  reveal_ = button(tr("Show in Explorer"), "fileReveal");
#endif
  reveal_->setToolTip(reveal_->text() + " (" + keyText("Ctrl+Return") + ")");
  open_ = button(tr("Open"), "fileOpen");
  open_->setToolTip(tr("Open") + " (" + keyText("Return") + ")");
  bottom->addWidget(copy_);
  bottom->addWidget(reveal_);
  bottom->addWidget(open_);
  outer->addLayout(bottom);

  debounce_.setSingleShot(true);
  debounce_.setInterval(65);
  returnTimer_.setSingleShot(true);
  returnTimer_.setInterval(750);
  noticeTimer_.setSingleShot(true);
  noticeTimer_.setInterval(2300);
  release_.setSingleShot(true);
  release_.setInterval(5 * 60 * 1000);
  connect(&release_, &QTimer::timeout, &engine_, &FileSearchEngine::stop);
  connect(&noticeTimer_, &QTimer::timeout, this, &FileSearchDialog::status);
  connect(search_, &QLineEdit::textChanged, this, [this] {
    returnTimer_.stop();
    pending_ = true;
    selectionChanged();
    debounce_.start();
  });
  connect(&debounce_, &QTimer::timeout, this, &FileSearchDialog::search);
  connect(scope_->menu(), &QMenu::aboutToShow, this, &FileSearchDialog::chooseScope);
  connect(refresh_, &QPushButton::clicked, this, [this] {
    if (engine_.building()) {
      debounce_.stop();
      engine_.stop();
    } else rebuild();
  });
  connect(tips, &QPushButton::clicked, this, [this, tips] {
    AppMenu menu(tips);
    menu.addAction(tr("Click an example to try it"))->setEnabled(false);
    menu.addSeparator();
    for (const auto& example : {QStringLiteral("2026 report"), QStringLiteral("*.pdf"),
          QStringLiteral("ext:mp4;mov"), QStringLiteral("path:Downloads -tmp"),
          QStringLiteral("\"%1\"").arg(tr("Screen Recording"))}) {
      menu.addAction(example, this, [this, example] {
        search_->setText(example);
        search_->setFocus();
      });
    }
    menu.exec(tips->mapToGlobal(QPoint(0, tips->height() + 4)));
  });
  connect(table_, &QTableView::customContextMenuRequested, this, &FileSearchDialog::contextMenu);
  connect(table_, &QTableView::doubleClicked, this, &FileSearchDialog::openSelection);
  connect(table_, &QTableView::pressed, this, [this] {
    explicitSelection_ = true;
    // A click on the still-visible rows can supersede an in-flight header sort.
    if (!pending_) resetSelection_ = false;
  });
  connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this,
          [this](const QModelIndex& current, const QModelIndex& previous) {
    if (updatingView_) return;
    if (current.isValid() && previous.isValid() && current.row() != previous.row())
      explicitSelection_ = true;
    selectionChanged();
  });
  // A header click also focuses the table. Only follow the file through a
  // sort if the user chose it, otherwise show the start of the new order.
  connect(table_->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this, [this] {
    if (!explicitSelection_) resetSelection_ = true;
  });
  connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          &FileSearchDialog::selectionChanged);
  connect(&engine_, &FileSearchEngine::resultsChanged, this, &FileSearchDialog::updateResults);
  connect(&engine_, &FileSearchEngine::statusChanged, this, &FileSearchDialog::status);
  connect(open_, &QPushButton::clicked, this, &FileSearchDialog::openSelection);
  connect(reveal_, &QPushButton::clicked, this, &FileSearchDialog::reveal);
  connect(copy_, &QPushButton::clicked, this, &FileSearchDialog::copy);
  connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, [this] {
    search_->setFocus();
    search_->selectAll();
  });
  connect(new QShortcut(QKeySequence("Ctrl+Shift+C"), this), &QShortcut::activated, this,
          &FileSearchDialog::copy);
  connect(new QShortcut(QKeySequence("Ctrl+Return"), this), &QShortcut::activated, this,
          &FileSearchDialog::reveal);
  if (QKeySequence(QKeySequence::Refresh) != QKeySequence("F5"))
    connect(new QShortcut(QKeySequence("F5"), this), &QShortcut::activated, this,
            &FileSearchDialog::rebuild);
  connect(new QShortcut(QKeySequence::Refresh, this), &QShortcut::activated, this,
          &FileSearchDialog::rebuild);
  connect(new QShortcut(QKeySequence::Close, this), &QShortcut::activated, this,
          &FileSearchDialog::reject);
  updateResults();
}

void FileSearchDialog::present() {
  showAndActivate();
  if (!engine_.isRunning()) startSearch();
  search_->setFocus();
  search_->selectAll();
}

void FileSearchDialog::showEvent(QShowEvent* event) {
  CommonDialog::showEvent(event);
  // Restoring from the taskbar bypasses present(). Resume a released
  // index, but leave a search the user stopped alone.
  release_.stop();
  engine_.setActive(true);
  if (resumeOnShow_ && !engine_.isRunning()) startSearch();
  resumeOnShow_ = false;
}

void FileSearchDialog::hideEvent(QHideEvent* event) {
  CommonDialog::hideEvent(event);
  returnTimer_.stop();
  resumeOnShow_ = engine_.isRunning();
  engine_.setActive(false);
  release_.start();
}

void FileSearchDialog::setFolder(const QString& path) {
  folder_ = path;
  updateScopeLabel();
  startSearch();
}

void FileSearchDialog::updateScopeLabel() {
  const auto& path = folder_;
  const auto label = path.isEmpty() ? wholeDisk() : QFileInfo(path).fileName();
  auto title = label.isEmpty() ? QDir::toNativeSeparators(path) : label;
  title = scope_->fontMetrics().elidedText(title, Qt::ElideMiddle, 140);
  scope_->setText(title.replace("&", "&&"));
  scope_->setToolTip(path.isEmpty() ? tr("Choose search location") : QDir::toNativeSeparators(path));
}

void FileSearchDialog::chooseScope() {
  auto& menu = *scope_->menu();
  menu.clear();
  const auto home = QDir::homePath();
  auto* disk = menu.addAction(wholeDisk(), this, [this] { setFolder({}); });
  disk->setCheckable(true);
  disk->setChecked(folder_.isEmpty());
  auto* user = menu.addAction(tr("Home folder"), this, [this, home] { setFolder(home); });
  user->setCheckable(true);
  user->setChecked(folder_ == home);
  menu.addAction(tr("Choose folder…"), this, [this] {
    const auto dir = QFileDialog::getExistingDirectory(this, tr("Choose folder"),
           folder_.isEmpty() ? QDir::homePath() : folder_);
    if (!dir.isEmpty()) setFolder(dir);
  });
#ifdef Q_OS_MACOS
  if (folder_.isEmpty()) {
    menu.addSeparator();
    auto* option = menu.addAction(tr("Use volume search (searchfs)"));
    option->setCheckable(true);
    option->setChecked(volume_);
    connect(option, &QAction::triggered, this, [this](bool on) {
      volume_ = on;
      QSettings().setValue("fileSearch/volume", on);
      rebuild();
    });
  }
#endif
  menu.addSeparator();
  auto* save = menu.addAction(tr("Save index on this device"));
  save->setObjectName("saveFileIndex");
  save->setCheckable(true);
  save->setChecked(persist_);
  connect(save, &QAction::triggered, this, [this](bool on) {
    persist_ = on;
    QSettings settings;
    settings.setValue("fileSearch/persist", on);
    if (!on) settings.remove("fileSearch/folder");
    const bool cleared = on || engine_.clearIndex();
    startSearch();
    if (!cleared) notice(tr("Could not remove the saved index."));
  });
  menu.addAction(tr("Rebuild index"), this, &FileSearchDialog::rebuild);
  const auto bytes = engine_.cacheBytes();
  const auto clearTitle = bytes > 0
      ? tr("Clear index and close (%1)").arg(sizeLocale().formattedDataSize(bytes, 1))
      : tr("Clear index and close");
  auto* clear = menu.addAction(clearTitle, this, [this] {
    QSettings().remove("fileSearch/folder");
    if (!engine_.clearIndex()) {
      notice(tr("Could not remove the saved index."));
      return;
    }
    hide();
    search_->clear();
  });
  clear->setObjectName("clearFileIndex");
}

void FileSearchDialog::rebuild() {
  startSearch(true);
}

void FileSearchDialog::startSearch(bool forceScan) {
  using Mode = FileSearchEngine::Mode;
  noticeTimer_.stop();
  if (persist_) QSettings().setValue("fileSearch/folder", folder_);
  const auto mode = !persist_ ? Mode::MemoryOnly : forceScan ? Mode::Rebuild : Mode::Reuse;
  engine_.start(folder_, volume_, mode);
  search();
}

void FileSearchDialog::search() {
  debounce_.stop();
  returnTimer_.stop();
  if (!engine_.isRunning()) {
    if (isVisible()) startSearch();
    return;
  }
  resetSelection_ = pending_ = true;
  selectionChanged();
  engine_.find(search_->text(), Kind(filters_->checkedId()));
}

int FileSearchDialog::pageRows() const {
  return std::max(1, table_->viewport()->height() / table_->verticalHeader()->defaultSectionSize());
}

void FileSearchDialog::selectLocalRow() {
  auto* selection = table_->selectionModel();
  const auto local = results_->index(selectedRow_ - results_->first(), 0);
  if (local.row() == table_->currentIndex().row() &&
      (!local.isValid() || selection->isSelected(table_->currentIndex()))) return;
  if (local.isValid()) {
    selection->setCurrentIndex(local, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  } else {
    // Keep the global selection when its row has scrolled out of the model.
    selection->clear();
  }
}

void FileSearchDialog::showWindow(int top) {
  if (!results_->windowed()) return;
  QScopedValueRollback<bool> guard(updatingView_, true);
  const int rows = pageRows();
  {
    QSignalBlocker block(fullScroll_);
    fullScroll_->setPageStep(rows);
    fullScroll_->setRange(0, std::max(0, results_->total() - rows));
    fullScroll_->setValue(top);
    top = fullScroll_->value();
  }
  const int horizontal = table_->horizontalScrollBar()->value();
  results_->moveWindow(top, rows);
  selectLocalRow();
  table_->verticalScrollBar()->setValue((top - results_->first()) * table_->rowHeight(0));
  table_->horizontalScrollBar()->setValue(horizontal);
}

void FileSearchDialog::updateResults() {
  const auto& result = engine_.result();
  const int previous = selectedRow_;
  const int scroll = table_->verticalScrollBar()->value();
  const int height = table_->verticalHeader()->defaultSectionSize();
  const bool wasWindowed = results_->windowed();
  int top = wasWindowed ? fullScroll_->value() : scroll / height;
  const int horizontal = table_->horizontalScrollBar()->value();
  int row = resetSelection_ ? 0 : std::max(0, previous);
  if (!resetSelection_ && selection_.id && (explicitSelection_ || top)) {
    const auto position = result.position(selection_);
    if (position < result.count && position < size_t(std::numeric_limits<int>::max()))
      row = int(position);
  }
  if (resetSelection_) top = 0;
  else if (previous >= top && previous - top <= pageRows())
    top = std::max(0, row - (previous - top));
  {
    QScopedValueRollback<bool> guard(updatingView_, true);
    results_->reload(!resetSelection_, row, top);
    if (resetSelection_ || !results_->rowCount()) explicitSelection_ = false;
    if (!debounce_.isActive()) pending_ = false;
    selectedRow_ = std::min(row, results_->total() - 1);
    selection_ = result.key(size_t(selectedRow_));
    if (wasWindowed != results_->windowed()) {
      table_->setVerticalScrollBarPolicy(results_->windowed() ? Qt::ScrollBarAlwaysOff
                                                             : Qt::ScrollBarAsNeeded);
      fullScroll_->setVisible(results_->windowed());
    }
    if (results_->windowed()) {
      showWindow(top);
    } else {
      selectLocalRow();
      int offset = std::min(top, results_->total()) * height;
      if (!resetSelection_ && !wasWindowed && previous >= 0)
        offset = scroll + (selectedRow_ - previous) * height;
      table_->verticalScrollBar()->setValue(offset);
    }
    table_->horizontalScrollBar()->setValue(horizontal);
  }
  resetSelection_ = false;
  updateActions();
  status();
  if (returnTimer_.isActive() && !pending_) {
    returnTimer_.stop();
    if (isVisible() && search_->hasFocus()) openSelection();
  }
}

void FileSearchDialog::status() {
  using Phase = FileSearchEngine::Phase;
  const bool building = engine_.building();
  const bool running = engine_.isRunning();
  const int count = results_->rowCount();
  if (building != showingProgress_ || refresh_->toolTip().isEmpty()) {
    showingProgress_ = building;
    refresh_->setIcon(QIcon(building ? ":/player-icons/stop.svg" : ":/player-icons/refresh.svg"));
    refresh_->setToolTip(building ? tr("Stop indexing") : tr("Rebuild index"));
    refresh_->setAccessibleName(refresh_->toolTip());
    progress_->setStyleSheet(building ? "background: #637eff" : "background: #343c50");
  }
  empty_->setVisible(!count);
  QString task;
  switch (engine_.phase()) {
    case Phase::Loading: task = tr("Loading local index…"); break;
    case Phase::Updating: task = tr("Syncing file changes…"); break;
    case Phase::Verifying: task = tr("Checking folders…"); break;
    case Phase::Saving: task = tr("Saving local index…"); break;
    default: break;
  }
  if (!count) {
    if (!running) {
      message_->setText(tr("Indexing stopped"));
      hint_->setText(tr("Refresh to start a new search."));
    } else if (building) {
      message_->setText(task.isEmpty() ? tr("Indexing files…") : task);
      hint_->setText(tr("Start typing now. Matches appear as files are indexed."));
    } else if (engine_.sorting()) {
      message_->setText(tr("Sorting results…"));
      hint_->clear();
    } else if (engine_.failures() && !engine_.indexed()) {
      message_->setText(tr("Cannot read this location"));
      hint_->setText(tr("Choose another folder or check its permissions."));
    } else {
      message_->setText(tr("No matching files"));
      hint_->setText(tr("Try fewer words, another file type or a different location."));
    }
  }
  if (noticeTimer_.isActive()) return;
  auto format = [](uint64_t value) { return QLocale().toString(qulonglong(value)); };
  QString text;
  if (!running) text = tr("Indexing stopped");
  else if (engine_.sorting() && !building) text = tr("Sorting results…");
  else {
    if (!engine_.query().empty() && (count || !building))
      text = tr("%1 results").arg(format(engine_.result().count)) + "   ·   ";
    if (building && !task.isEmpty()) text += task;
    else text += (building ? tr("Indexing %1…") : tr("%1 indexed")).arg(format(engine_.indexed()));
    if (building) text += "   ·   " + tr("%1 s").arg(engine_.buildTimeMs() / 1000);
    if (engine_.stale()) text += "   ·   " + tr("Refresh recommended");
    else if (engine_.failures()) text += "   ·   " + tr("Some locations unavailable");
    else if (engine_.cacheFailed()) text += "   ·   " + tr("Index not saved");
    else if (engine_.skipped()) text += "   ·   " + tr("%1 skipped").arg(format(engine_.skipped()));
  }
  summary_->setText(text);
  QStringList detail{text};
  if (running && !building && engine_.indexed()) {
    QStringList methods;
#ifdef Q_OS_MACOS
    if (engine_.usedVolume()) methods << "searchfs";
    if (engine_.usedDirectory()) methods << "getattrlistbulk";
#else
    if (engine_.usedVolume()) methods << "NTFS MFT";
    if (engine_.usedDirectory()) methods << "FindFirstFileExW";
#endif
    const auto seconds = QLocale().toString(engine_.buildTimeMs() / 1000., 'f', 2);
    if (engine_.restored()) {
      detail << tr("Local index loaded and updated in %1 s").arg(seconds);
      if (engine_.verifiedTree())
        detail << tr("Change history unavailable. Folders were checked individually.");
      else detail << tr("%1 folders checked for changes").arg(format(engine_.replayedDirectories()));
    }
    if (engine_.scanned())
      detail << tr("Index built in %1 s with %2").arg(seconds, methods.join(" + "));
  }
  if (engine_.skipped()) detail << tr("Some items could not be read. Results may be incomplete.");
  if (persist_)
    detail << tr("The local index stores names and paths. File contents are not indexed.");
  else detail << tr("Only file names and paths are kept in memory.");
  summary_->setToolTip(detail.join('\n'));
}

void FileSearchDialog::notice(const QString& text) {
  summary_->setText(text);
  noticeTimer_.start();
}

bool FileSearchDialog::eventFilter(QObject* obj, QEvent* event) {
  if (table_ && obj == table_->viewport() && results_->windowed()) {
    if (event->type() == QEvent::Resize) {
      QTimer::singleShot(0, this, [this] { showWindow(fullScroll_->value()); });
    } else if (event->type() == QEvent::Wheel) {
      auto* wheel = static_cast<QWheelEvent*>(event);
      if (wheel->angleDelta().y() && !(wheel->modifiers() & Qt::ShiftModifier)) {
        QApplication::sendEvent(fullScroll_, wheel);
        return true;
      }
    }
  }
  if ((obj == search_ || obj == table_) && event->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
      if (key->modifiers() & Qt::ControlModifier) reveal();
      else if (pending_ && obj == search_ && engine_.isRunning() && !engine_.building()) {
        // Fast typists can press Return within the debounce interval. Only
        // honor that press for this query, never for the previous selection.
        if (debounce_.isActive()) search();
        if (pending_) returnTimer_.start();
      } else openSelection();
      return true;
    }
    const auto k = key->key();
    const bool jump = obj == table_ && results_->windowed() && (k == Qt::Key_Home || k == Qt::Key_End);
    if (jump || ((obj == search_ || results_->windowed()) &&
        (k == Qt::Key_Down || k == Qt::Key_Up || k == Qt::Key_PageDown || k == Qt::Key_PageUp))) {
      returnTimer_.stop();
      if (pending_ || !results_->rowCount()) return true;
      const int page = pageRows();
      const int step = k == Qt::Key_Down ? 1 : k == Qt::Key_Up ? -1 :
                       k == Qt::Key_PageDown ? page : -page;
      const int next = jump ? (k == Qt::Key_Home ? 0 : results_->total() - 1) :
          int(std::clamp<qint64>(qint64(selectedRow_) + step, 0, results_->total() - 1));
      if (next >= results_->rowCount() && results_->canFetchMore({})) results_->fetchMore({});
      const int horizontal = table_->horizontalScrollBar()->value();
      if (results_->windowed()) {
        fullScroll_->setValue(std::clamp(fullScroll_->value(), next - page + 1, next));
      }
      explicitSelection_ = true;
      resetSelection_ = false;
      table_->setCurrentIndex(results_->index(next - results_->first(), 0));
      table_->horizontalScrollBar()->setValue(horizontal);
      return true;
    }
    if (obj == table_ && key->matches(QKeySequence::Copy)) {
      copy();
      return true;
    }
    if (obj == table_ && !(key->modifiers() & (Qt::AltModifier | Qt::ControlModifier |
                                                 Qt::MetaModifier)) &&
        !key->text().isEmpty() && key->text().at(0).isPrint()) {
      search_->setFocus();
      search_->insert(key->text());
      return true;
    }
  }
  return CommonDialog::eventFilter(obj, event);
}

QString FileSearchDialog::selectedPath() const {
  if (pending_ || selectedRow_ < 0) return {};
  return FileSearch::displayPath(engine_.result().item(size_t(selectedRow_)).path);
}

void FileSearchDialog::selectionChanged() {
  if (updatingView_) return;
  selectedRow_ = table_->selectionModel()->isSelected(table_->currentIndex())
                   ? results_->first() + table_->currentIndex().row() : -1;
  selection_ = engine_.result().key(size_t(selectedRow_));
  updateActions();
}

void FileSearchDialog::updateActions() {
  const bool selected = !selectedPath().isEmpty();
  for (auto* b : {copy_, reveal_, open_}) b->setEnabled(selected);
}

void FileSearchDialog::contextMenu(const QPoint& pos) {
  const auto index = table_->indexAt(pos);
  if (!index.isValid() || pending_) return;
  table_->selectionModel()->setCurrentIndex(index,
      QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  AppMenu menu(this);
  menu.addAction(open_->text() + '\t' + keyText("Return"), this, &FileSearchDialog::openSelection);
  menu.addAction(reveal_->text() + '\t' + keyText("Ctrl+Return"), this, &FileSearchDialog::reveal);
  menu.addAction(copy_->text() + '\t' + keyText("Ctrl+Shift+C"), this, &FileSearchDialog::copy);
  menu.exec(table_->viewport()->mapToGlobal(pos));
}

void FileSearchDialog::openSelection() {
  const auto path = selectedPath();
  if (path.isEmpty()) return;
  const QFileInfo file(path);
  if (!file.exists()) return notice(tr("File unavailable. Refresh the index."));
  if (file.isFile() && (PlaylistModel::isSupportedImage(path) || PlaylistModel::isSupportedVideo(path))) {
    hide();
    emit openMedia(path);
  } else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
    notice(tr("Could not open the selected item."));
  }
}

void FileSearchDialog::reveal() {
  const auto path = selectedPath();
  if (path.isEmpty()) return;
  if (!QFileInfo::exists(path)) return notice(tr("File unavailable. Refresh the index."));
#ifdef Q_OS_MACOS
  const bool ok = QProcess::startDetached("/usr/bin/open", {"-R", path});
#else
  const bool ok = QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(path)});
#endif
  if (!ok) notice(tr("Could not open the selected item."));
}

void FileSearchDialog::copy() {
  const auto path = selectedPath();
  if (path.isEmpty()) return;
  QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
  notice(tr("Path copied"));
}
