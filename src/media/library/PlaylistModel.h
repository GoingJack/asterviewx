#pragma once

#include <QAbstractListModel>
#include <QStringList>
#include <QSet>
#include <QVector>

class PlaylistModel final : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role {
    FilePathRole = Qt::UserRole + 1,
    DurationRole,
    CurrentRole,
    MissingRole,
    FavoriteRole,
  };

  struct Item {
    QString filePath;
    qint64 durationMs = 0;
    bool favorite = false;
  };

  explicit PlaylistModel(QObject* parent = nullptr);

  int rowCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role) const override;
  Qt::ItemFlags flags(const QModelIndex& index) const override;
  Qt::DropActions supportedDropActions() const override;
  QStringList mimeTypes() const override;
  QMimeData* mimeData(const QModelIndexList& indexes) const override;
  bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                    int column, const QModelIndex& parent) override;
  bool moveRows(const QModelIndex& sourceParent, int sourceRow, int count,
                const QModelIndex& destinationParent, int destinationChild) override;
  bool removeRows(int row, int count, const QModelIndex& parent = {}) override;

  // Inserts one model batch. It stores file metadata only and never opens an
  // image or creates a thumbnail.
  int addFiles(const QStringList& files, bool keepMissing = false, bool images = false);
  int prependFiles(const QStringList& files, bool keepMissing = false,
                   bool images = false);
  void clear();
  QString fileAt(int row) const;
  qint64 durationAt(int row) const;
  QStringList files() const;
  QVector<Item> items() const;
  void setItems(const QVector<Item>& items);
  int currentIndex() const;
  void setCurrentIndex(int index);
  void setDuration(int row, qint64 durationMs);
  void setFavorite(int row, bool favorite);
  bool isFavorite(int row) const;
  int indexOf(const QString& filePath) const;
  static bool isSupportedVideo(const QString& filePath);
  static bool isSupportedImage(const QString& filePath);

 signals:
  void currentIndexChanged(int index);

 private:
  QString normalizedPath(const QString& path) const;
  void restoreCurrentPath(const QString& path, int fallback = -1);

  QVector<Item> items_;
  QSet<QString> knownPaths_;
  int currentIndex_ = -1;
};
