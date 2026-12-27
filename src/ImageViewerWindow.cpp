#include "ImageViewerWindow.h"
#include "AppMenu.h"
#include "AppSettings.h"
#include "MediaFiles.h"
#include "OcrPanel.h"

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
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

ImageViewerWindow::ImageViewerWindow(QWidget* parent, QAction* openPreview, Mode mode)
    : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto* toolbar = new QToolBar(this);
  toolbar->setMovable(false);
  toolbar->setIconSize(QSize(20, 20));
  toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
  toolbar->setObjectName("imageBar");
  const auto addIconAction = [toolbar, this](const QString& icon, const QString& text,
                                             auto slot) {
    QAction* action = toolbar->addAction(QIcon(icon), text);
    connect(action, &QAction::triggered, this, slot);
    return action;
  };
  previousAction_ = addIconAction(":/player-icons/image-previous.svg", tr("Previous image"), &ImageViewerWindow::previousImage);
  nextAction_ = addIconAction(":/player-icons/image-next.svg", tr("Next image"), &ImageViewerWindow::nextImage);
  const bool library = mode == Mode::Library;
  previousAction_->setVisible(library);
  nextAction_->setVisible(library);
  if (library) toolbar->addSeparator();
  addIconAction(":/player-icons/zoom-out.svg", tr("Zoom out"), &ImageViewerWindow::zoomOut);
  addIconAction(":/player-icons/zoom-in.svg", tr("Zoom in"), &ImageViewerWindow::zoomIn);
  zoomLabel_ = new QLabel(toolbar);
  zoomLabel_->setAlignment(Qt::AlignCenter);
  zoomLabel_->setMinimumWidth(52);
  zoomLabel_->setObjectName("zoomLevel");
  toolbar->addWidget(zoomLabel_);
  addIconAction(":/player-icons/fit.svg", tr("Fit to window"), &ImageViewerWindow::fitImage);
  addIconAction(":/player-icons/actual-size.svg", tr("Actual size"), &ImageViewerWindow::actualSize);
  toolbar->addSeparator();
  addIconAction(":/player-icons/rotate-left.svg", tr("Rotate left"), &ImageViewerWindow::rotateLeft);
  addIconAction(":/player-icons/rotate-right.svg", tr("Rotate right"), &ImageViewerWindow::rotateRight);
  toolbar->addSeparator();
  ocrAction_ = toolbar->addAction(QIcon(":/player-icons/ocr.svg"), tr("Extract text (OCR)"));
  ocrAction_->setObjectName("extractText");
  ocrAction_->setIconText("OCR");
  ocrAction_->setCheckable(true);
  ocrAction_->setShortcut(QKeySequence("Ctrl+T"));
  ocrAction_->setAutoRepeat(false);
  ocrAction_->setToolTip(ocrAction_->text() + " (" +
                        ocrAction_->shortcut().toString(QKeySequence::NativeText) + ")");
  if (auto* button = qobject_cast<QToolButton*>(toolbar->widgetForAction(ocrAction_))) {
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setObjectName("ocrToggle");
  }
  copyAction_ = addIconAction(":/player-icons/copy.svg", tr("Copy image"), &ImageViewerWindow::copyImage);
  saveAction_ = addIconAction(":/player-icons/download.svg", tr("Save a copy of the original"), &ImageViewerWindow::saveImageAs);
  exportAction_ = addIconAction(":/player-icons/capture.svg", tr("Export rotated image or current GIF frame…"), &ImageViewerWindow::exportImage);
  if (library)
    addIconAction(":/player-icons/folder.svg", tr("Open images"), &ImageViewerWindow::openImages);
  auto* spacer = new QWidget(toolbar);
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  toolbar->addWidget(spacer);
  if (openPreview) toolbar->addAction(openPreview);
  if (library) {
    QAction* mediaListAction = toolbar->addAction(
        QIcon(":/player-icons/playlist.svg"), tr("Media list"));
    connect(mediaListAction, &QAction::triggered, this, &ImageViewerWindow::mediaListRequested);
  }
  layout->addWidget(toolbar);

  scene_ = new QGraphicsScene(this);
  pixmapItem_ = scene_->addPixmap({});
  // Use high-quality image rendering:
  // the view and item both use high quality interpolation while scaling.
  pixmapItem_->setTransformationMode(Qt::SmoothTransformation);
  view_ = new QGraphicsView(scene_, this);
  view_->setBackgroundBrush(QColor("#10131b"));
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
  view_->installEventFilter(this);
  auto* splitter = new QSplitter(Qt::Horizontal, this);
  splitter->setObjectName("imageSplitter");
  splitter->setChildrenCollapsible(false);
  splitter->addWidget(view_);
  ocr_ = new OcrPanel(view_, splitter);
  splitter->addWidget(ocr_);
  splitter->setStretchFactor(0, 1);
  splitter->setStretchFactor(1, 0);
  layout->addWidget(splitter, 1);
  connect(ocr_, &OcrPanel::closeRequested, this, [this] { ocrAction_->setChecked(false); });
  connect(ocrAction_, &QAction::toggled, this, [this, splitter](bool checked) {
    if (checked) {
      refreshOcr();
      const int width = qBound(250, splitter->width() / 3, 360);
      splitter->setSizes({qMax(1, splitter->width() - width), width});
    } else {
      ocr_->stop();
      if (movie_ && movie_->state() == QMovie::Paused) movie_->setPaused(false);
    }
    view_->setFocus();
    if (fitToWindow_) fitImage();
  });
  if (!library) {
    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, [this] {
      extractText();
      focusOcrSearch();
    });
  }
  view_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(view_, &QWidget::customContextMenuRequested, this, [this, openPreview](const QPoint& pos) {
    AppMenu menu(this);
    if (openPreview) {
      menu.addAction(openPreview);
      menu.addSeparator();
    }
    if (ocrAction_->isChecked()) ocr_->addActions(menu);
    menu.addAction(ocrAction_);
    menu.addAction(tr("Extract text from clipboard image"), this, &ImageViewerWindow::pasteImageRequested);
    menu.addAction(QIcon(":/player-icons/clipboard.svg"), tr("Clipboard history"),
                   this, &ImageViewerWindow::historyRequested);
    menu.addSeparator();
    menu.addAction(copyAction_);
    menu.addAction(saveAction_);
    menu.addAction(exportAction_);
    menu.exec(view_->viewport()->mapToGlobal(pos));
  });

  auto* footer = new QFrame(this);
  footer->setObjectName("imageFooter");
  auto* info = new QHBoxLayout(footer);
  info->setContentsMargins(16, 8, 16, 8);
  info->setSpacing(16);
  fileLabel_ = new QLabel(footer);
  fileLabel_->setObjectName("imageName");
  fileLabel_->setTextFormat(Qt::PlainText);
  fileLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  fileLabel_->installEventFilter(this);
  infoLabel_ = new QLabel(footer);
  infoLabel_->setObjectName("imageDetails");
  info->addWidget(fileLabel_, 1);
  info->addWidget(infoLabel_);
  layout->addWidget(footer);
  updateActions();
}

void ImageViewerWindow::clearImage() {
  stopMovie();
  ocrAction_->setChecked(false);
  currentFile_.clear();
  snapshotLabel_.clear();
  currentIndex_ = -1;
  count_ = 0;
  pixmapItem_->setPixmap({});
  updateFileLabel();
  infoLabel_->clear();
  updateActions();
}

void ImageViewerWindow::showImage(const QString& path, int position, int count) {
  currentIndex_ = position;
  count_ = count;
  if (currentFile_ != path) {
    currentFile_ = path;
    snapshotLabel_.clear();
    if (ocrAction_->isChecked()) ocr_->stop();
    pixmapItem_->setPixmap({});
    updateActions();
    loadCurrentImage();
    if (pixmapItem_->pixmap().isNull()) ocrAction_->setChecked(false);
    else refreshOcr();
  } else {
    updateTitle();
    updateActions();
  }
}

void ImageViewerWindow::showSnapshot(const QImage& image, const QString& label, bool withOcr) {
  clearImage();
  if (image.isNull()) return;
  snapshotLabel_ = label;
  updateFileLabel();
  setPixels(image);
  if (withOcr) extractText();
}

void ImageViewerWindow::extractText() {
  if (ocrAction_->isEnabled()) ocrAction_->setChecked(true);
}

void ImageViewerWindow::bindOcrSettings(AppSettings* settings) {
  connect(settings, &AppSettings::ocrEngineChanged, ocr_, &OcrPanel::engineChanged);
}

void ImageViewerWindow::refreshOcr() {
  if (!ocrAction_->isChecked() || pixmapItem_->pixmap().isNull()) return;
  if (movie_ && movie_->state() == QMovie::Running) movie_->setPaused(true);
  ocr_->start(pixmapItem_->pixmap().toImage(), rotation_, currentFile_);
}

bool ImageViewerWindow::dismissOcr() {
  if (!ocrAction_->isChecked()) return false;
  if (!ocr_->cancelPicking()) ocrAction_->setChecked(false);
  return true;
}

bool ImageViewerWindow::focusOcrSearch() {
  if (!ocrAction_->isChecked()) return false;
  ocr_->focusSearch();
  return true;
}

void ImageViewerWindow::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && dismissOcr()) return;
  if (event->key() == Qt::Key_Left) previousImage();
  else if (event->key() == Qt::Key_Right) nextImage();
  else if (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal) zoomIn();
  else if (event->key() == Qt::Key_Minus) zoomOut();
  else if (event->key() == Qt::Key_0) fitImage();
  else QWidget::keyPressEvent(event);
}

void ImageViewerWindow::previousImage() { if (previousAction_->isEnabled()) emit navigate(-1); }
void ImageViewerWindow::nextImage() { if (nextAction_->isEnabled()) emit navigate(1); }
void ImageViewerWindow::zoomIn() { setZoom(zoom_ * 1.25); }
void ImageViewerWindow::zoomOut() { setZoom(zoom_ / 1.25); }
void ImageViewerWindow::actualSize() { setZoom(1.0); }
void ImageViewerWindow::rotateLeft() { rotateBy(270); }
void ImageViewerWindow::rotateRight() { rotateBy(90); }

void ImageViewerWindow::rotateBy(int degrees) {
  rotation_ = (rotation_ + degrees) % 360;
  if (fitToWindow_) fitImage();
  else applyTransform();
  refreshOcr();
}

qreal ImageViewerWindow::fitScale() const {
  const auto size = pixmapItem_->pixmap().size();
  const auto bounds = rotation_ % 180 ? size.transposed() : size;
  const auto viewport = view_->viewport()->size();
  if (bounds.isEmpty() || viewport.isEmpty()) return 1.0;
  return qMin(5.0, 0.94 * qMin(qreal(viewport.width()) / bounds.width(),
                               qreal(viewport.height()) / bounds.height()));
}

void ImageViewerWindow::setZoom(qreal scale) {
  fitToWindow_ = false;
  // A long screenshot can fit at less than 10%. Zooming out must not enlarge it.
  zoom_ = qBound(qMin(0.1, fitScale()), scale, 5.0);
  applyTransform();
}

void ImageViewerWindow::fitImage() {
  fitToWindow_ = true;
  if (pixmapItem_->pixmap().isNull() || view_->viewport()->size().isEmpty()) return;
  zoom_ = fitScale();
  applyTransform();
}

bool ImageViewerWindow::eventFilter(QObject* watched, QEvent* event) {
  // A splitter can finish resizing the image after the OCR toggle returns.
  if (watched == view_->viewport() && event->type() == QEvent::Resize && fitToWindow_)
    fitImage();
  if (watched == view_ && event->type() == QEvent::KeyPress && ocrAction_->isChecked()) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->matches(QKeySequence::Copy)) { ocr_->copy(); return true; }
    if (key->matches(QKeySequence::SelectAll)) { ocr_->selectAll(); return true; }
    if (key->key() == Qt::Key_Escape) return dismissOcr();
    const auto* scroll = view_->horizontalScrollBar();
    if (key->modifiers() == Qt::NoModifier && scroll->minimum() == scroll->maximum()) {
      if (key->key() == Qt::Key_Left) { previousImage(); return true; }
      if (key->key() == Qt::Key_Right) { nextImage(); return true; }
    }
  }
  if (watched == fileLabel_ && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange))
    updateFileLabel();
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
    setZoom(zoom_ * factor);
    event->accept();
    return true;
  }
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
  if (watched == view_->viewport() && event->type() == QEvent::NativeGesture) {
    auto* gesture = static_cast<QNativeGestureEvent*>(event);
    if (gesture->gestureType() == Qt::ZoomNativeGesture) {
      setZoom(zoom_ * (1.0 + gesture->value()));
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
      (source.isEmpty() ? snapshotLabel_ : QFileInfo(source).completeBaseName()) + tr(" - export"),
      MediaFiles::imageFilter(), &filter);
  if (path.isEmpty()) return;
  const QString error = MediaFiles::writeImage(
      frame, MediaFiles::imageDestination(path, filter), source);
  if (!error.isEmpty()) QMessageBox::warning(this, tr("Export image"), error);
}

void ImageViewerWindow::loadCurrentImage() {
  stopMovie();
  const QString path = currentFile_;
  updateFileLabel();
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
  setPixels(image);
}

void ImageViewerWindow::setPixels(const QImage& image) {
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
  ocrAction_->setEnabled(hasImage);
  saveAction_->setVisible(snapshotLabel_.isEmpty());
  saveAction_->setEnabled(hasImage && !currentFile_.isEmpty());
  exportAction_->setEnabled(hasImage);
}

void ImageViewerWindow::updateFileLabel() {
  const QString name = currentFile_.isEmpty() ? snapshotLabel_ : QFileInfo(currentFile_).fileName();
  const auto caption = fileLabel_->fontMetrics().elidedText(name, Qt::ElideMiddle, fileLabel_->width());
  fileLabel_->setText(caption);
  fileLabel_->setToolTip(caption == name ? QString() : name);
}

void ImageViewerWindow::updateTitle() {
  const QPixmap pixmap = pixmapItem_->pixmap();
  const auto size = rotation_ % 180 ? pixmap.size().transposed() : pixmap.size();
  if (!snapshotLabel_.isEmpty()) {
    infoLabel_->setText(QString("%1 × %2").arg(size.width()).arg(size.height()));
    return;
  }
  const QString counter = currentIndex_ < 0 ? tr("Outside current filter")
                                           : tr("%1 / %2").arg(currentIndex_ + 1).arg(count_);
  infoLabel_->setText(tr("%1 × %2  ·  %3").arg(size.width()).arg(size.height()).arg(counter));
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
  if (zoomLabel_) zoomLabel_->setText(zoom_ < 0.01 ? QStringLiteral("<1%")
                                                  : QStringLiteral("%1%").arg(qRound(zoom_ * 100.0)));
}
