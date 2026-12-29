#include "PlaylistModel.h"

#include <QColor>
#include <QDataStream>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QMimeData>
#include <QSet>
#include <QUrl>

#include <algorithm>

namespace {

QString formattedDuration(qint64 milliseconds) {
  if (milliseconds <= 0) return QStringLiteral("--:--");
  const qint64 seconds = milliseconds / 1000;
  const qint64 hours = seconds / 3600;
  const qint64 minutes = (seconds % 3600) / 60;
  const qint64 remainder = seconds % 60;
  if (hours > 0) {
    return QStringLiteral("%1:%2:%3").arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(remainder, 2, 10, QLatin1Char('0'));
  }
  return QStringLiteral("%1:%2").arg(minutes, 2, 10, QLatin1Char('0'))
      .arg(remainder, 2, 10, QLatin1Char('0'));
}

}  // namespace

PlaylistModel::PlaylistModel(QObject* parent) : QAbstractListModel(parent) {}

int PlaylistModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : items_.size();
}

QVariant PlaylistModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= items_.size()) return {};
  const Item& item = items_[index.row()];
  const QFileInfo info(item.filePath);
  const bool missing = (role == MissingRole || role == Qt::DisplayRole ||
                        role == Qt::ForegroundRole) && !info.exists();
  switch (role) {
    case Qt::DisplayRole:
      return QStringLiteral("%1%2\n%3")
          .arg(index.row() == currentIndex_ ? QStringLiteral("▶  ") : QString(),
               info.fileName(),
          missing ? tr("File missing") : formattedDuration(item.durationMs));
    case Qt::ForegroundRole:
      if (missing) return QColor(255, 112, 112);
      return {};
    case Qt::ToolTipRole:
      return QDir::toNativeSeparators(item.filePath);
    case FilePathRole:
      return item.filePath;
    case DurationRole:
      return item.durationMs;
    case CurrentRole:
      return index.row() == currentIndex_;
    case MissingRole:
      return missing;
    case FavoriteRole:
      return item.favorite;
    default:
      return {};
  }
}

Qt::ItemFlags PlaylistModel::flags(const QModelIndex& index) const {
  if (!index.isValid()) return Qt::ItemIsDropEnabled;
  return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled |
         Qt::ItemIsDropEnabled;
}

Qt::DropActions PlaylistModel::supportedDropActions() const {
  return Qt::MoveAction | Qt::CopyAction;
}

QStringList PlaylistModel::mimeTypes() const {
  return {QStringLiteral("application/x-asterviewx-playlist-rows"),
          QStringLiteral("text/uri-list")};
}

QMimeData* PlaylistModel::mimeData(const QModelIndexList& indexes) const {
  auto* mime = new QMimeData;
  QByteArray encoded;
  QDataStream stream(&encoded, QIODevice::WriteOnly);
  QList<QUrl> urls;
  QSet<int> rows;
  for (const QModelIndex& index : indexes) {
    if (!index.isValid() || rows.contains(index.row())) continue;
    rows.insert(index.row());
    stream << index.row();
    urls.push_back(QUrl::fromLocalFile(fileAt(index.row())));
  }
  mime->setData(QStringLiteral("application/x-asterviewx-playlist-rows"), encoded);
  mime->setUrls(urls);
  return mime;
}

bool PlaylistModel::dropMimeData(const QMimeData* data, Qt::DropAction action,
                                 int row, int, const QModelIndex& parent) {
  if (!data || action == Qt::IgnoreAction) return true;
  if (data->hasFormat(QStringLiteral("application/x-asterviewx-playlist-rows"))) {
    QByteArray encoded = data->data(QStringLiteral("application/x-asterviewx-playlist-rows"));
    QDataStream stream(&encoded, QIODevice::ReadOnly);
    QList<int> rows;
    while (!stream.atEnd()) {
      int sourceRow = -1;
      stream >> sourceRow;
      if (sourceRow >= 0 && sourceRow < items_.size() && !rows.contains(sourceRow)) {
        rows.push_back(sourceRow);
      }
    }
    if (rows.isEmpty()) return false;
    std::sort(rows.begin(), rows.end());

    const int destination = std::clamp(
        row >= 0 ? row : (parent.isValid() ? parent.row() : static_cast<int>(items_.size())),
        0, static_cast<int>(items_.size()));
    int insertion = destination;
    QVector<Item> moved;
    moved.reserve(rows.size());
    for (int sourceRow : rows) {
      moved.push_back(items_[sourceRow]);
      if (sourceRow < destination) --insertion;
    }

    const QString currentPath = fileAt(currentIndex_);
    beginResetModel();
    for (auto iterator = rows.crbegin(); iterator != rows.crend(); ++iterator) {
      items_.removeAt(*iterator);
    }
    for (int i = 0; i < moved.size(); ++i) items_.insert(insertion + i, moved[i]);
    currentIndex_ = -1;
    for (int i = 0; i < items_.size(); ++i) {
      if (items_[i].filePath == currentPath) {
        currentIndex_ = i;
        break;
      }
    }
    if (currentIndex_ < 0 && !items_.isEmpty()) currentIndex_ = 0;
    endResetModel();
    emit currentIndexChanged(currentIndex_);
    return true;
  }
  if (data->hasUrls()) {
    QStringList files;
    for (const QUrl& url : data->urls()) {
      if (!url.isLocalFile()) continue;
      const QString path = url.toLocalFile();
      if (!QFileInfo(path).isDir()) {
        files << path;
        continue;
      }
      QDirIterator iterator(path, QDir::Files, QDirIterator::Subdirectories);
      while (iterator.hasNext()) {
        const QString child = iterator.next();
        if (isSupportedVideo(child)) files << child;
      }
    }
    return addFiles(files) >= 0;
  }
  return false;
}

bool PlaylistModel::moveRows(const QModelIndex& sourceParent, int sourceRow, int count,
                             const QModelIndex& destinationParent, int destinationChild) {
  if (sourceParent.isValid() || destinationParent.isValid() || count <= 0 ||
      sourceRow < 0 || sourceRow + count > items_.size() || destinationChild < 0 ||
      destinationChild > items_.size() ||
      (destinationChild >= sourceRow && destinationChild <= sourceRow + count)) {
    return false;
  }
  const QString currentPath = fileAt(currentIndex_);
  beginMoveRows({}, sourceRow, sourceRow + count - 1, {}, destinationChild);
  QVector<Item> moved;
  moved.reserve(count);
  for (int i = 0; i < count; ++i) moved.push_back(items_.takeAt(sourceRow));
  const int insertion = destinationChild > sourceRow ? destinationChild - count
                                                      : destinationChild;
  for (int i = 0; i < moved.size(); ++i) items_.insert(insertion + i, moved[i]);
  endMoveRows();
  restoreCurrentPath(currentPath);
  return true;
}

bool PlaylistModel::removeRows(int row, int count, const QModelIndex& parent) {
  if (parent.isValid() || row < 0 || count <= 0 || row + count > items_.size()) return false;
  const QString currentPath = fileAt(currentIndex_);
  const bool removedCurrent = currentIndex_ >= row && currentIndex_ < row + count;
  beginRemoveRows({}, row, row + count - 1);
  for (int i = 0; i < count; ++i) {
    knownPaths_.remove(items_[row].filePath);
    items_.removeAt(row);
  }
  endRemoveRows();
  restoreCurrentPath(removedCurrent ? QString() : currentPath,
                     items_.isEmpty() ? -1 : std::min(row, static_cast<int>(items_.size()) - 1));
  return true;
}

int PlaylistModel::addFiles(const QStringList& files, bool keepMissing, bool images) {
  QVector<Item> additions;
  additions.reserve(files.size());
  for (const QString& path : files) {
    const QString normalized = normalizedPath(path);
    if (normalized.isEmpty() || knownPaths_.contains(normalized)) continue;
    if ((!QFileInfo::exists(normalized) && !keepMissing) ||
        !(images ? isSupportedImage(normalized) : isSupportedVideo(normalized))) continue;
    knownPaths_.insert(normalized);
    additions.push_back({normalized, 0});
  }
  if (additions.isEmpty()) return -1;
  const int first = items_.size();
  beginInsertRows({}, first, first + additions.size() - 1);
  items_ += additions;
  endInsertRows();
  if (currentIndex_ < 0) setCurrentIndex(first);
  return first;
}

int PlaylistModel::prependFiles(const QStringList& files, bool keepMissing,
                                bool images) {
  QVector<Item> additions;
  additions.reserve(files.size());
  for (const QString& path : files) {
    const QString normalized = normalizedPath(path);
    if (normalized.isEmpty() || knownPaths_.contains(normalized)) continue;
    if ((!QFileInfo::exists(normalized) && !keepMissing) ||
        !(images ? isSupportedImage(normalized) : isSupportedVideo(normalized))) continue;
    knownPaths_.insert(normalized);
    additions.push_back({normalized, 0});
  }
  if (additions.isEmpty()) return -1;
  beginInsertRows({}, 0, additions.size() - 1);
  for (int i = additions.size() - 1; i >= 0; --i) items_.prepend(additions[i]);
  if (currentIndex_ >= 0) currentIndex_ += additions.size();
  endInsertRows();
  if (currentIndex_ < 0) setCurrentIndex(0);
  else emit currentIndexChanged(currentIndex_);
  return 0;
}

void PlaylistModel::clear() {
  if (items_.isEmpty()) return;
  beginResetModel();
  items_.clear();
  knownPaths_.clear();
  currentIndex_ = -1;
  endResetModel();
  emit currentIndexChanged(-1);
}

QString PlaylistModel::fileAt(int row) const {
  return row >= 0 && row < items_.size() ? items_[row].filePath : QString();
}

qint64 PlaylistModel::durationAt(int row) const {
  return row >= 0 && row < items_.size() ? items_[row].durationMs : 0;
}

QStringList PlaylistModel::files() const {
  QStringList result;
  for (const Item& item : items_) result << item.filePath;
  return result;
}

QVector<PlaylistModel::Item> PlaylistModel::items() const { return items_; }

void PlaylistModel::setItems(const QVector<Item>& items) {
  beginResetModel();
  items_ = items;
  knownPaths_.clear();
  for (const Item& item : items_) knownPaths_.insert(item.filePath);
  currentIndex_ = items_.isEmpty() ? -1 : 0;
  endResetModel();
  emit currentIndexChanged(currentIndex_);
}

int PlaylistModel::currentIndex() const { return currentIndex_; }

void PlaylistModel::setCurrentIndex(int index) {
  if (items_.isEmpty()) {
    index = -1;
  } else if (index < 0 || index >= items_.size()) {
    // A non-empty playlist always has a current item.  This also makes an
    // out-of-date restored index fall back to a valid row instead of leaving
    // the list visually unselected.
    index = currentIndex_ >= 0 && currentIndex_ < items_.size() ? currentIndex_ : 0;
  }
  if (currentIndex_ == index) return;
  currentIndex_ = index;
  // The panel repaints just the old and new delegate rectangles in response
  // to currentIndexChanged. Avoid dataChanged here: QListView's batched
  // layout invalidates its complete viewport for that signal on macOS.
  emit currentIndexChanged(currentIndex_);
}

void PlaylistModel::setDuration(int row, qint64 durationMs) {
  if (row < 0 || row >= items_.size() || durationMs <= 0 || items_[row].durationMs == durationMs) return;
  items_[row].durationMs = durationMs;
  emit dataChanged(index(row), index(row), {Qt::DisplayRole, DurationRole});
}

void PlaylistModel::setFavorite(int row, bool favorite) {
  if (row < 0 || row >= items_.size() || items_[row].favorite == favorite) return;
  items_[row].favorite = favorite;
  emit dataChanged(index(row), index(row), {FavoriteRole});
}

bool PlaylistModel::isFavorite(int row) const {
  return row >= 0 && row < items_.size() && items_[row].favorite;
}

int PlaylistModel::indexOf(const QString& filePath) const {
  const QString normalized = normalizedPath(filePath);
  for (int i = 0; i < items_.size(); ++i) if (items_[i].filePath == normalized) return i;
  return -1;
}

bool PlaylistModel::isSupportedVideo(const QString& filePath) {
  static const QSet<QString> extensions = {
      QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("mov"),
      QStringLiteral("avi"), QStringLiteral("webm"), QStringLiteral("flv"),
      QStringLiteral("m4v"), QStringLiteral("ts"), QStringLiteral("mts"),
      QStringLiteral("mpeg"), QStringLiteral("mpg"), QStringLiteral("wmv")};
  return extensions.contains(QFileInfo(filePath).suffix().toLower());
}

bool PlaylistModel::isSupportedImage(const QString& filePath) {
  static const QSet<QString> extensions = {
      QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
      QStringLiteral("gif"), QStringLiteral("bmp"), QStringLiteral("webp"),
      QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("heic"),
      QStringLiteral("heif")};
  return extensions.contains(QFileInfo(filePath).suffix().toLower());
}

QString PlaylistModel::normalizedPath(const QString& path) const {
  QFileInfo info(path);
  const QString canonical = info.canonicalFilePath();
  return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

void PlaylistModel::restoreCurrentPath(const QString& path, int fallback) {
  const int target = path.isEmpty() ? fallback : indexOf(path);
  setCurrentIndex(target >= 0 ? target : fallback);
}
