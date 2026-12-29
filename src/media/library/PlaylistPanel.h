#pragma once

#include <QModelIndex>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QWidget>

class QAbstractItemView;
class QListView;
class QItemSelectionModel;
class QLabel;
class PlaylistModel;
class QPushButton;
class MediaFilter;
class QLineEdit;
class QComboBox;
class QStackedWidget;
class QTreeView;
class FolderTreeModel;
class ThumbnailLoader;

class PlaylistPanel final : public QWidget {
  Q_OBJECT

 public:
  explicit PlaylistPanel(PlaylistModel* model, QWidget* parent = nullptr);
  QSize sizeHint() const override;
  QListView* view() const;
  void setModel(PlaylistModel* model);
  void setImageListActive(bool active);
  void setScreenshotDirectory(const QString& directory);
  void setRecordingDirectory(const QString& directory);
  void setPlayMode(int mode);
  void scrollToCurrent();
  void refreshThumbnails();
  void focusSearch();
  void revealFile(const QString& file);
  // Source rows in the exact order shown by the active group/filter.
  int browseCount() const;
  int browsePosition(int sourceRow) const;
  int sourceRowAt(int position) const;
  QModelIndex replacementForRemoval(const QSet<int>& rows) const;
  void setCaptureDirectories(const QStringList& directories);

 protected:
  bool event(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 signals:
  void addFilesRequested();
  void addFolderRequested();
  void previewRequested(int row);
  void openInNewWindowRequested(const QString& path);
  void extractTextRequested(const QString& path);
  void transcribeRequested(const QString& path);
  void playRequested(int row);
  void removeRequested(const QModelIndexList& indexes);
  void clearRequested();
  void playModeChanged(int mode);
  void closeRequested();
  void listModeRequested(bool images);
  void favoriteChanged();
  void browseChanged();

 private:
  void showContextMenu(QAbstractItemView* view, const QPoint& position);
  void syncCurrentRow();
  void bindModel();
  void bindSelection(QItemSelectionModel* selection);
  void updateBrowseView();
  void updateEmptyState();
  QModelIndex visibleIndex(int sourceRow) const;
  int removableRow() const;
  void requestVisibleThumbnails();
  QPixmap thumbnailForPath(const QString& path) const;
  void cacheThumbnail(const QString& path, const QImage& image);
  QModelIndex sourceIndex(const QModelIndex& viewIndex) const;
  void setBrowseMode(int mode);
  void rebuildFolderTree();
  void openFolderItem(const QModelIndex& index, bool play);

  PlaylistModel* model_ = nullptr;
  QListView* view_ = nullptr;
  MediaFilter* filter_ = nullptr;
  QLineEdit* search_ = nullptr;
  QComboBox* sort_ = nullptr;
  QStringList captureDirectories_;
  QStackedWidget* browserStack_ = nullptr;
  QLabel* emptyLabel_ = nullptr;
  QTreeView* folderTree_ = nullptr;
  FolderTreeModel* folderModel_ = nullptr;
  QPushButton* modeButton_ = nullptr;
  QPushButton* videoListButton_ = nullptr;
  QPushButton* imageListButton_ = nullptr;
  QPushButton* allButton_ = nullptr;
  QPushButton* favoritesButton_ = nullptr;
  QPushButton* foldersButton_ = nullptr;
  QPushButton* screenshotsButton_ = nullptr;
  QPushButton* recordingsButton_ = nullptr;
  QWidget* playbackFooter_ = nullptr;
  QPushButton* addFilesButton_ = nullptr;
  QPushButton* addFolderButton_ = nullptr;
  QPushButton* removeButton_ = nullptr;
  QPushButton* clearButton_ = nullptr;
  ThumbnailLoader* thumbnailLoader_ = nullptr;
  QHash<QString, QPixmap> thumbnails_;
  QList<QString> thumbnailLru_;
  QSet<QString> unavailableThumbnails_;
  bool imageListConfigured_ = false;
  bool imageListActive_ = false;
  int browseMode_ = 0;
  QString screenshotDirectory_;
  QString recordingDirectory_;
  int paintedCurrentRow_ = -1;
};
