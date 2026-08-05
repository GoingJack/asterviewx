#pragma once

#include <QModelIndex>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QWidget>

class QListView;
class QLabel;
class PlaylistModel;
class QPushButton;
class ThumbnailLoader;

class PlaylistPanel final : public QWidget {
  Q_OBJECT

 public:
  explicit PlaylistPanel(PlaylistModel* model, QWidget* parent = nullptr);
  QListView* view() const;
  void setModel(PlaylistModel* model);
  void setImageListActive(bool active);
  void setPlayMode(int mode);
  int playMode() const;
  void scrollToCurrent();
  void refreshThumbnails();

 protected:
  bool event(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 signals:
  void addFilesRequested();
  void addFolderRequested();
  void previewRequested(int row);
  void playRequested(int row);
  void removeRequested(const QModelIndexList& indexes);
  void clearRequested();
  void playModeChanged(int mode);
  void closeRequested();
  void listModeRequested(bool images);

 private:
  void showContextMenu(const QPoint& position);
  void syncCurrentRow();
  void requestVisibleThumbnails();
  QPixmap thumbnailForPath(const QString& path) const;
  void cacheThumbnail(const QString& path, const QImage& image);

  PlaylistModel* model_ = nullptr;
  QListView* view_ = nullptr;
  QPushButton* modeButton_ = nullptr;
  QLabel* title_ = nullptr;
  QPushButton* videoListButton_ = nullptr;
  QPushButton* imageListButton_ = nullptr;
  QWidget* playbackFooter_ = nullptr;
  QPushButton* addFilesButton_ = nullptr;
  QPushButton* addFolderButton_ = nullptr;
  QPushButton* removeButton_ = nullptr;
  QPushButton* clearButton_ = nullptr;
  int playMode_ = 0;
  ThumbnailLoader* thumbnailLoader_ = nullptr;
  QHash<QString, QPixmap> thumbnails_;
  QList<QString> thumbnailLru_;
  QSet<QString> unavailableThumbnails_;
  bool imageListConfigured_ = false;
  bool imageListActive_ = false;
  int paintedCurrentRow_ = -1;
};
