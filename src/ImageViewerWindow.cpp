#include "ImageViewerWindow.h"
#include "MediaFiles.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMovie>
#include <QNativeGestureEvent>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

ImageViewerWindow::ImageViewerWindow(QWidget* parent) : QWidget(parent) {
  // Tooltips are top-level widgets, so styling them on the toolbar does not
  // reliably reach the native tooltip window on every Qt platform.
  qApp->setStyleSheet(qApp->styleSheet() +
      QStringLiteral("QToolTip { color: #FCFCFC; background-color: #2B2D33; "
                     "border: 1px solid #535762; border-radius: 4px; "
                     "padding: 5px 8px; font-size: 12px; }"));

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto* toolbar = new QToolBar(this);
  toolbar->setMovable(false);
  toolbar->setIconSize(QSize(20, 20));
  toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
  toolbar->setStyleSheet("QToolBar { background: #202124; color: white; border: 0; spacing: 4px; padding: 5px; }"
                         "QToolButton { color: white; border: 0; border-radius: 16px; padding: 0; min-width: 32px; max-width: 32px; min-height: 32px; max-height: 32px; }"
                         "QToolButton:hover { background: rgba(255,255,255,30); }");
  const auto addIconAction = [toolbar, this](const QString& icon, const QString& text,
                                             auto slot) {
    QAction* action = toolbar->addAction(QIcon(icon), text);
    connect(action, &QAction::triggered, this, slot);
    return action;
  };
  previousAction_ = addIconAction(":/player-icons/image-previous.svg", tr("Previous image"), &ImageViewerWindow::previousImage);
  nextAction_ = addIconAction(":/player-icons/image-next.svg", tr("Next image"), &ImageViewerWindow::nextImage);
  toolbar->addSeparator();
  addIconAction(":/player-icons/zoom-out.svg", tr("Zoom out"), &ImageViewerWindow::zoomOut);
  addIconAction(":/player-icons/zoom-in.svg", tr("Zoom in"), &ImageViewerWindow::zoomIn);
  zoomLabel_ = new QLabel(toolbar);
  zoomLabel_->setAlignment(Qt::AlignCenter);
  zoomLabel_->setMinimumWidth(52);
  zoomLabel_->setStyleSheet("color: #FCFCFC; font-size: 13px; padding: 0 3px;");
  toolbar->addWidget(zoomLabel_);
  addIconAction(":/player-icons/fit.svg", tr("Fit to window"), &ImageViewerWindow::fitImage);
  addIconAction(":/player-icons/actual-size.svg", tr("Actual size"), &ImageViewerWindow::actualSize);
  toolbar->addSeparator();
  addIconAction(":/player-icons/rotate-left.svg", tr("Rotate left"), &ImageViewerWindow::rotateLeft);
  addIconAction(":/player-icons/rotate-right.svg", tr("Rotate right"), &ImageViewerWindow::rotateRight);
  toolbar->addSeparator();
  copyAction_ = addIconAction(":/player-icons/copy.svg", tr("Copy image"), &ImageViewerWindow::copyImage);
  saveAction_ = addIconAction(":/player-icons/download.svg", tr("Save a copy of the original"), &ImageViewerWindow::saveImageAs);
  exportAction_ = addIconAction(":/player-icons/capture.svg", tr("Export rotated image or current GIF frame…"), &ImageViewerWindow::exportImage);
  addIconAction(":/player-icons/folder.svg", tr("Open images"), &ImageViewerWindow::openImages);
  toolbar->addSeparator();
  QAction* mediaListAction = toolbar->addAction(
      QIcon(":/player-icons/playlist.svg"), tr("Media list"));
  connect(mediaListAction, &QAction::triggered,
          this, &ImageViewerWindow::mediaListRequested);
  layout->addWidget(toolbar);

  scene_ = new QGraphicsScene(this);
  pixmapItem_ = scene_->addPixmap({});
  // Use high-quality image rendering:
  // the view and item both use high quality interpolation while scaling.
  pixmapItem_->setTransformationMode(Qt::SmoothTransformation);
  view_ = new QGraphicsView(scene_, this);
  view_->setBackgroundBrush(QColor(18, 18, 20));
  view_->setFrameShape(QFrame::NoFrame);
  // The image is panned with the hand cursor; native scrollbars are visual
  // noise while zooming, especially with a trackpad.
  view_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  view_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  view_->setRenderHint(QPainter::SmoothPixmapTransform);
  view_->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
  view_->setResizeAnchor(QGraphicsView::AnchorViewCenter);
  view_->setDragMode(QGraphicsView::ScrollHandDrag);
  view_->viewport()->installEventFilter(this);
  layout->addWidget(view_, 1);

  infoLabel_ = new QLabel(this);
  infoLabel_->setAlignment(Qt::AlignCenter);
  infoLabel_->setStyleSheet("background: #202124; color: rgba(255,255,255,210); padding: 6px;");
  layout->addWidget(infoLabel_);
  updateActions();
}

void ImageViewerWindow::clearImage() {
  stopMovie();
  currentFile_.clear();
  currentIndex_ = -1;
  count_ = 0;
  pixmapItem_->setPixmap({});
  infoLabel_->clear();
  updateActions();
}

void ImageViewerWindow::showImage(const QString& path, int position, int count) {
  currentIndex_ = position;
  count_ = count;
  if (currentFile_ != path) {
    currentFile_ = path;
    pixmapItem_->setPixmap({});
    updateActions();
    loadCurrentImage();
  } else {
    updateTitle();
    updateActions();
  }
}

void ImageViewerWindow::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Left) previousImage();
  else if (event->key() == Qt::Key_Right) nextImage();
  else if (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal) zoomIn();
  else if (event->key() == Qt::Key_Minus) zoomOut();
  else if (event->key() == Qt::Key_0) fitImage();
  else QWidget::keyPressEvent(event);
}

void ImageViewerWindow::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  if (pixmapItem_ && !pixmapItem_->pixmap().isNull()) fitImage();
}

void ImageViewerWindow::previousImage() { if (previousAction_->isEnabled()) emit navigate(-1); }
void ImageViewerWindow::nextImage() { if (nextAction_->isEnabled()) emit navigate(1); }
void ImageViewerWindow::zoomIn() { zoom_ = qMin(zoom_ * 1.25, 5.0); applyTransform(); }
void ImageViewerWindow::zoomOut() { zoom_ = qMax(zoom_ / 1.25, 0.1); applyTransform(); }
void ImageViewerWindow::actualSize() { zoom_ = 1.0; applyTransform(); }
void ImageViewerWindow::rotateLeft() { rotation_ = (rotation_ + 270) % 360; applyTransform(); }
void ImageViewerWindow::rotateRight() { rotation_ = (rotation_ + 90) % 360; applyTransform(); }

void ImageViewerWindow::fitImage() {
  const QPixmap pixmap = pixmapItem_->pixmap();
  if (pixmap.isNull() || view_->viewport()->size().isEmpty()) return;
  view_->resetTransform();
  view_->rotate(rotation_);
  const QRectF bounds = view_->transform().mapRect(QRectF(pixmap.rect()));
  zoom_ = qBound(0.1, qMin(view_->viewport()->width() / bounds.width(),
                            view_->viewport()->height() / bounds.height()) * 0.94, 5.0);
  applyTransform();
}

bool ImageViewerWindow::eventFilter(QObject* watched, QEvent* event) {
  if (watched == view_->viewport() && event->type() == QEvent::Wheel) {
    auto* wheel = static_cast<QWheelEvent*>(event);
    // On macOS, two-finger scrolling pans the image;
    // zoom is reserved for the system pinch gesture or Command + wheel.
    // Qt exposes Command as ControlModifier on macOS.
    if (!(wheel->modifiers() & Qt::ControlModifier)) {
      return QWidget::eventFilter(watched, event);
    }
    const QPoint delta = !wheel->pixelDelta().isNull() ? wheel->pixelDelta()
                                                         : wheel->angleDelta();
    if (delta.y() == 0) return QWidget::eventFilter(watched, event);
    // A Mac trackpad sends a stream of fine-grained pixel deltas. The same
    // exponential curve also keeps a mouse wheel responsive but controlled.
    const qreal factor = std::pow(1.0018, delta.y());
    zoom_ = qBound(0.1, zoom_ * factor, 5.0);
    applyTransform();
    event->accept();
    return true;
  }
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
  if (watched == view_->viewport() && event->type() == QEvent::NativeGesture) {
    auto* gesture = static_cast<QNativeGestureEvent*>(event);
    if (gesture->gestureType() == Qt::ZoomNativeGesture) {
      zoom_ = qBound(0.1, zoom_ * (1.0 + gesture->value()), 5.0);
      applyTransform();
      event->accept();
      return true;
    }
  }
#endif
  return QWidget::eventFilter(watched, event);
}

void ImageViewerWindow::openImages() {
  const QStringList files = QFileDialog::getOpenFileNames(this, tr("Open images"), {},
      tr("Images (*.jpg *.jpeg *.png *.gif *.bmp *.webp *.tif *.tiff *.heic *.heif);;All files (*)"));
  if (!files.isEmpty()) emit openImagesRequested(files);
}

QImage ImageViewerWindow::renderedImage() const {
  const QImage pixels = pixmapItem_->pixmap().toImage();
  return rotation_ ? pixels.transformed(QTransform().rotate(rotation_)) : pixels;
}

void ImageViewerWindow::copyImage() {
  const QImage frame = renderedImage();
  if (!frame.isNull()) QApplication::clipboard()->setImage(frame);
}

void ImageViewerWindow::saveImageAs() {
  if (currentFile_.isEmpty()) return;
  const QString source = currentFile_;
  const QFileInfo info(source);
  const QString target = QFileDialog::getSaveFileName(this, tr("Save original image"),
      info.fileName(), tr("Original (*.%1)").arg(info.suffix()));
  if (target.isEmpty()) return;
  if (QFileInfo(target).suffix().compare(info.suffix(), Qt::CaseInsensitive) != 0) {
    QMessageBox::information(this, tr("Save original"), tr("Use Export to change the image format."));
    return;
  }
  const QString error = MediaFiles::copyOriginal(source, target);
  if (!error.isEmpty()) QMessageBox::warning(this, tr("Save original"), error);
}

void ImageViewerWindow::exportImage() {
  const QString source = currentFile_;
  const QImage frame = renderedImage();
  if (frame.isNull()) return;
  QString filter;
  const QString path = QFileDialog::getSaveFileName(this, tr("Export current image"),
      QFileInfo(source).completeBaseName() + tr(" - export"), MediaFiles::imageFilter(), &filter);
  if (path.isEmpty()) return;
  const QString error = MediaFiles::writeImage(
      frame, MediaFiles::imageDestination(path, filter), source);
  if (!error.isEmpty()) QMessageBox::warning(this, tr("Export image"), error);
}

void ImageViewerWindow::loadCurrentImage() {
  stopMovie();
  const QString path = currentFile_;
  infoLabel_->clear();
  // File extensions are not reliable: some download services name JPEG
  // thumbnails with a .gif suffix. Inspect the bytes through QImageReader and
  // only enter the animated path when the file is actually GIF data.
  QImageReader probe(path);
  probe.setAutoTransform(true);
  const QByteArray format = probe.format().toLower();
  // QImageReader returns the first GIF frame. Keep genuine animated GIFs as a
  // QMovie instead, with CacheNone so a long animation never retains every
  // frame.
  if (format == QByteArrayLiteral("gif")) {
    movie_ = new QMovie(path, QByteArrayLiteral("gif"), this);
    movie_->setCacheMode(QMovie::CacheNone);
    if (!movie_->isValid() || !movie_->jumpToFrame(0)) {
      const QString error = movie_->lastErrorString();
      stopMovie();
      QMessageBox::warning(this, tr("Open image"), error);
      return;
    }
    connect(movie_, &QMovie::frameChanged, this,
            [this](int) { showMovieFrame(); });
    rotation_ = 0;
    showMovieFrame();
    updateActions();
    fitImage();
    movie_->start();
    return;
  }
  QImageReader reader(path);
  reader.setAutoTransform(true);
  const QImage image = reader.read();
  if (image.isNull()) { QMessageBox::warning(this, tr("Open image"), reader.errorString()); return; }
  QPixmap pixmap = QPixmap::fromImage(image, Qt::AutoColor);
  // Image files contain physical pixels, not UI assets.  Treating a regular
  // image as an @2x asset makes its logical size half as large on Retina
  // screens and forces an unnecessary blurry upscale during fitting.
  pixmap.setDevicePixelRatio(1.0);
  pixmapItem_->setPixmap(pixmap);
  scene_->setSceneRect(pixmapItem_->boundingRect());
  rotation_ = 0;
  updateTitle();
  updateActions();
  fitImage();
}

void ImageViewerWindow::stopMovie() {
  if (!movie_) return;
  movie_->stop();
  movie_->deleteLater();
  movie_ = nullptr;
}

void ImageViewerWindow::showMovieFrame() {
  if (!movie_) return;
  QPixmap pixmap = movie_->currentPixmap();
  if (pixmap.isNull()) return;
  // GIF frames are image pixels, not retina UI assets.
  pixmap.setDevicePixelRatio(1.0);
  const QSize previousSize = pixmapItem_->pixmap().size();
  pixmapItem_->setPixmap(pixmap);
  if (previousSize != pixmap.size()) {
    scene_->setSceneRect(pixmapItem_->boundingRect());
    fitImage();
  }
  updateTitle();
}

void ImageViewerWindow::updateActions() {
  const bool hasImage = !pixmapItem_->pixmap().isNull();
  previousAction_->setEnabled(currentIndex_ > 0 || (currentIndex_ < 0 && count_ > 0));
  nextAction_->setEnabled(currentIndex_ + 1 < count_);
  copyAction_->setEnabled(hasImage);
  saveAction_->setEnabled(hasImage);
  exportAction_->setEnabled(hasImage);
}

void ImageViewerWindow::updateTitle() {
  const QPixmap pixmap = pixmapItem_->pixmap();
  const auto size = rotation_ % 180 ? pixmap.size().transposed() : pixmap.size();
  const QString counter = currentIndex_ < 0 ? tr("Outside current filter")
                                           : tr("%1 / %2").arg(currentIndex_ + 1).arg(count_);
  infoLabel_->setText(tr("%1  •  %2 × %3  •  %4").arg(QFileInfo(currentFile_).fileName())
                          .arg(size.width()).arg(size.height()).arg(counter));
}

void ImageViewerWindow::applyTransform() {
  view_->resetTransform();
  view_->scale(zoom_, zoom_);
  view_->rotate(rotation_);
  view_->centerOn(pixmapItem_);
  updateTitle();
  updateZoomLabel();
}

void ImageViewerWindow::updateZoomLabel() {
  if (zoomLabel_) zoomLabel_->setText(QStringLiteral("%1%").arg(qRound(zoom_ * 100.0)));
}
