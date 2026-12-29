#include "PinnedScreenshot.h"

#include "media/MediaFiles.h"
#include "ui/AppIcons.h"
#include "ui/menu/AppMenu.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QStandardPaths>
#include <QWheelEvent>

#include <cmath>

PinnedScreenshot::PinnedScreenshot(const QImage& image, const QRect& globalRect)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      image_(image), originalSize_(globalRect.size()) {
  setWindowTitle(tr("Pinned screenshot"));
  setAttribute(Qt::WA_DeleteOnClose);
  setAttribute(Qt::WA_QuitOnClose, false);
  setFocusPolicy(Qt::StrongFocus);
  setCursor(Qt::OpenHandCursor);
  setToolTip(tr("Drag to move · Wheel to zoom · Ctrl+wheel for opacity · Double-click to close"));
  setGeometry(globalRect);
}

QString PinnedScreenshot::chooseDestination(QWidget* parent) {
  const auto folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
  const auto name = QStringLiteral("AsterViewX %1")
                        .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss-zzz"));
  QString filter;
  auto path = QFileDialog::getSaveFileName(parent, tr("Save screenshot as…"),
                                           QDir(folder).filePath(name),
                                           MediaFiles::imageFilter(), &filter);
  if (path.isEmpty()) return {};
  const auto destination = MediaFiles::imageDestination(path, filter);
  if (destination != path && QFileInfo::exists(destination) &&
      QMessageBox::question(parent, tr("Save screenshot as…"),
                            tr("Replace the existing file?\n%1").arg(destination),
                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
    return {};
  return destination;
}

QString PinnedScreenshot::saveAs(QWidget* parent, const QImage& image) {
  const QString destination = chooseDestination(parent);
  if (destination.isEmpty()) return {};
  const QString error = MediaFiles::writeImage(image, destination);
  if (!error.isEmpty()) {
    QMessageBox::warning(parent, tr("Save screenshot as…"), error);
    return {};
  }
  return destination;
}

void PinnedScreenshot::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 1);
  painter.drawImage(rect(), image_);
  if (isActiveWindow()) {
    painter.setPen(QColor("#839aff"));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
  }
}

void PinnedScreenshot::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return;
  dragOffset_ = event->pos();
  setCursor(Qt::ClosedHandCursor);
  raise();
}

void PinnedScreenshot::mouseMoveEvent(QMouseEvent* event) {
  if (!(event->buttons() & Qt::LeftButton)) return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  const QPoint point = event->globalPosition().toPoint();
#else
  const QPoint point = event->globalPos();
#endif
  move(point - dragOffset_);
}

void PinnedScreenshot::mouseReleaseEvent(QMouseEvent*) {
  setCursor(Qt::OpenHandCursor);
}

void PinnedScreenshot::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) close();
}

void PinnedScreenshot::zoomAt(qreal factor, const QPoint& anchor) {
  const qreal next = qBound<qreal>(0.1, factor, 8.0);
  const auto extent = (originalSize_ * next).expandedTo(QSize(1, 1));
  const QPoint corner = mapToGlobal(anchor) - anchor * (next / zoom_);
  zoom_ = next;
  setGeometry(QRect(corner, extent));
}

void PinnedScreenshot::resetView() {
  zoomAt(1, rect().center());
  setWindowOpacity(1.0);
}

void PinnedScreenshot::wheelEvent(QWheelEvent* event) {
  const qreal steps = event->angleDelta().y() / 120.0;
  if (event->modifiers().testFlag(Qt::ControlModifier)) {
    setWindowOpacity(qBound<qreal>(0.2, windowOpacity() + steps * 0.1, 1.0));
  } else {
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    const auto anchor = event->position().toPoint();
#else
    const auto anchor = event->pos();
#endif
    zoomAt(zoom_ * std::pow(1.12, steps), anchor);
  }
  event->accept();
}

void PinnedScreenshot::copy() {
  QApplication::clipboard()->setImage(image_);
}

void PinnedScreenshot::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) close();
  else if (event->matches(QKeySequence::Copy)) copy();
  else if (event->matches(QKeySequence::Save)) saveAs(this, image_);
  else if (event->key() == Qt::Key_0) resetView();
  else QWidget::keyPressEvent(event);
}

void PinnedScreenshot::contextMenuEvent(QContextMenuEvent* event) {
  AppMenu menu(this);
  menu.addAction(AppIcons::get("screenshot-copy"), tr("Copy\tCtrl+C"),
                 this, &PinnedScreenshot::copy);
  menu.addAction(AppIcons::get("download"), tr("Save as…\tCtrl+S"),
                 this, [this] { saveAs(this, image_); });
  menu.addAction(AppIcons::get("ocr"), tr("Extract text (OCR)"),
                 this, &PinnedScreenshot::extractTextRequested);
  menu.addSeparator();
  menu.addAction(tr("Reset zoom and opacity\t0"), this, &PinnedScreenshot::resetView);
  menu.addAction(tr("Close pin\tEsc"), this, &QWidget::close);
  menu.exec(event->globalPos());
}
