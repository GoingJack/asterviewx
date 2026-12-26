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
  enum class Mode { Library, Standalone };
  explicit ImageViewerWindow(QWidget* parent = nullptr, QAction* openPreview = nullptr,
                             Mode mode = Mode::Library);

  void showImage(const QString& path, int position, int count);
  void clearImage();
  QString currentFile() const { return currentFile_; }
  QImage renderedImage() const;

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
  void exportImage();

 signals:
  void navigate(int direction);
  void openImagesRequested(const QStringList& files);
  void mediaListRequested();

 private:
  void loadCurrentImage();
  void stopMovie();
  void showMovieFrame();
  void updateActions();
  void updateFileLabel();
  void updateTitle();
  void updateZoomLabel();
  void applyTransform();

  QString currentFile_;
  int count_ = 0;
  int currentIndex_ = -1;
  qreal zoom_ = 1.0;
  int rotation_ = 0;
  QGraphicsScene* scene_ = nullptr;
  QGraphicsView* view_ = nullptr;
  QGraphicsPixmapItem* pixmapItem_ = nullptr;
  QMovie* movie_ = nullptr;
  QLabel* fileLabel_ = nullptr;
  QLabel* infoLabel_ = nullptr;
  QLabel* zoomLabel_ = nullptr;
  QAction* previousAction_ = nullptr;
  QAction* nextAction_ = nullptr;
  QAction* copyAction_ = nullptr;
  QAction* saveAction_ = nullptr;
  QAction* exportAction_ = nullptr;
};
