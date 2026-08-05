#pragma once

#include <QStringList>
#include <QWidget>

class QAction;
class QGraphicsPixmapItem;
class QGraphicsScene;
class QGraphicsView;
class QKeyEvent;
class QLabel;
class QMovie;
class QResizeEvent;

class ImageViewerWindow final : public QWidget {
  Q_OBJECT

 public:
  explicit ImageViewerWindow(QWidget* parent = nullptr);

  void showImages(const QStringList& files, const QString& currentFile = {});
  // Switch within the already loaded image list without rebuilding it.
  bool showCurrentFile(const QString& file);
  void setCurrentIndex(int index);
  static bool isSupportedImage(const QString& filePath);

 protected:
  void keyPressEvent(QKeyEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 public slots:
  void previousImage();
  void nextImage();
  void zoomIn();
  void zoomOut();
  void fitImage();
  void actualSize();
  void rotateLeft();
  void rotateRight();
  void openImages();
  void copyImage();
  void saveImageAs();

 signals:
  void currentIndexChanged(int index);
  void openImagesRequested(const QStringList& files);
  void mediaListRequested();

 private:
  void loadCurrentImage();
  void stopMovie();
  void showMovieFrame();
  void updateActions();
  void updateTitle();
  void updateZoomLabel();
  void applyTransform();

  QStringList files_;
  int currentIndex_ = -1;
  qreal zoom_ = 1.0;
  int rotation_ = 0;
  QGraphicsScene* scene_ = nullptr;
  QGraphicsView* view_ = nullptr;
  QGraphicsPixmapItem* pixmapItem_ = nullptr;
  QMovie* movie_ = nullptr;
  QLabel* infoLabel_ = nullptr;
  QLabel* zoomLabel_ = nullptr;
  QAction* previousAction_ = nullptr;
  QAction* nextAction_ = nullptr;
  QAction* copyAction_ = nullptr;
  QAction* saveAction_ = nullptr;
};
