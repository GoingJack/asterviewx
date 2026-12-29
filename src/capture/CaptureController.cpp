#include "CaptureController.h"

#include "ScreenSelectionOverlay.h"
#include "media/ImageExport.h"
#include "media/viewer/PinnedScreenshot.h"
#include "recording/ScreenRecordSetupDialog.h"
#include "recording/ScreenRecorderService.h"
#include "screenshot/ScreenshotDesktop.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QPointer>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>

namespace {
// Long screenshots can be tens of megapixels. Keep compression and the
// atomic file commit off the UI thread, even if the user exits mid-write.
class ScreenshotWriter final : public QThread {
 public:
  ScreenshotWriter(const QImage& image, const QString& path)
      : QThread(qApp), image(image), path(path) {}
  ~ScreenshotWriter() override { wait(); }
  const QImage image;
  const QString path;
  QString error;

 private:
  void run() override { error = ImageExport::write(image, path); }
};
}  // namespace

CaptureController::CaptureController(QWidget* host, ScreenRecorderService& recorder)
    : host_(host), recorder_(recorder) {
  pending_.setSingleShot(true);
  connect(&pending_, &QTimer::timeout, this, &CaptureController::grabDesktop);
  connect(&recorder_, &ScreenRecorderService::recordingStarted, this, [this] {
    if (overlay_) overlay_->setRecording(true);
  });
  connect(&recorder_, &ScreenRecorderService::recordingPaused, this, [this](bool paused) {
    if (overlay_) overlay_->setPaused(paused);
  });
  connect(&recorder_, &ScreenRecorderService::recordingFinished,
          this, &CaptureController::recordingFinished);
}

CaptureController::~CaptureController() {
  delete overlay_;
}

QString CaptureController::screenshotDirectory() {
  const QString pictures = QSettings().value("paths/pictures", QStandardPaths::writableLocation(
      QStandardPaths::PicturesLocation)).toString();
  return QDir(pictures.isEmpty() ? QDir::homePath() : pictures)
      .filePath(QStringLiteral("AsterViewX Screenshots"));
}

QString CaptureController::recordingDirectory() {
  const QString movies = QSettings().value("paths/movies", QStandardPaths::writableLocation(
      QStandardPaths::MoviesLocation)).toString();
  return QDir(movies.isEmpty() ? QDir::homePath() : movies)
      .filePath(QStringLiteral("AsterViewX Recordings"));
}

QStringList CaptureController::recordingLocations() {
  return QSettings().value("screenRecord/locations").toStringList();
}

bool CaptureController::busy() const {
  return selecting() || recorder_.isActive();
}

void CaptureController::scheduleScreenshot(bool dismissingPopup, ScreenshotUnit unit) {
  if (busy()) return;
  unit_ = unit;
  pending_.start(dismissingPopup ? 200 : 0);
}

void CaptureController::grabDesktop() {
  const auto frames = ScreenshotDesktop::grab();
  if (frames.isEmpty()) {
    QMessageBox::warning(host_, tr("Screenshot"), tr("Unable to capture the selected screen."));
    return;
  }
  createOverlay();
  overlay_->beginDesktopScreenshot(frames, true, unit_);
}

void CaptureController::configureRecording() {
  if (busy()) return;
  QString error;
  if (!recorder_.requestScreenRecordingPermission(&error)) {
    QMessageBox::warning(host_, tr("Screen recording"), error);
    return;
  }
  ScreenRecordSetupDialog dialog(host_->isVisible() && !host_->isMinimized() ? host_ : nullptr);
  connect(&dialog, &ScreenRecordSetupDialog::recordingConfigured, this,
          [this](const ScreenRecordOptions& options) {
            createOverlay();
            overlay_->begin(options);
          });
  dialog.exec();
}

void CaptureController::startRecording(QScreen* screen, const QRect& screenRect,
                                       const ScreenRecordOptions& options) {
  const bool gif = options.format == ScreenRecordOptions::Format::Gif;
  // GIF recordings belong to the image library and are therefore stored with
  // screenshots; MP4 recordings remain in the recordings directory.
  const QString outputDirectory = options.outputDirectory.isEmpty()
      ? (gif ? screenshotDirectory() : recordingDirectory()) : options.outputDirectory;
  if (!QDir().mkpath(outputDirectory)) {
    QMessageBox::warning(host_, tr("Screen recording"),
                         tr("Unable to create the recordings folder."));
    cancelSelection();
    return;
  }
  const QStorageInfo storage(outputDirectory);
  constexpr qint64 kMinimumFreeBytes = 512LL * 1024 * 1024;
  if (!storage.isValid() || storage.bytesAvailable() < kMinimumFreeBytes) {
    QMessageBox::warning(host_, tr("Screen recording"),
                         tr("At least 512 MB of free disk space is required to start recording."));
    cancelSelection();
    return;
  }
  const QString output = QDir(outputDirectory).filePath(
      "AsterViewX Recording " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss-zzz") +
      (gif ? ".gif" : ".mp4"));
  // The platform excludes or hides both of our windows. Keep the exact
  // selected pixels and let the encoder align the outer edges to even sizes.
  overlay_->setStarting(true);
  emit recordingStarting(options.hideMainWindow);
  if (!recorder_.start(screen, screenRect, output, options, overlay_->winId(), overlay_->toolbarId())) {
    cancelSelection();
    emit recordingStartFailed();
    QMessageBox::warning(host_, tr("Screen recording"), tr("Unable to start screen recording."));
  }
}

void CaptureController::recordingFinished(const QString& path) {
  const QFileInfo file(path);
  const bool gif = file.suffix().compare("gif", Qt::CaseInsensitive) == 0;
  const QString canonical = file.canonicalPath();
  const QString dir = canonical.isEmpty() ? file.absolutePath() : canonical;
  const QString defaultDir = gif ? screenshotDirectory() : recordingDirectory();
  auto locations = recordingLocations();
  if (dir != defaultDir && !locations.contains(dir)) {
    locations.append(dir);
    QSettings().setValue("screenRecord/locations", locations);
    emit locationsChanged(locations);
  }
  emit recordingSaved(path, gif);
}

void CaptureController::createOverlay() {
  cancelSelection();
  // Hiding the player must not hide the active selection or its toolbar.
  overlay_ = new ScreenSelectionOverlay(nullptr);
  connect(overlay_, &ScreenSelectionOverlay::recordingRequested, this, &CaptureController::startRecording);
  connect(overlay_, &ScreenSelectionOverlay::pauseRequested, &recorder_, &ScreenRecorderService::setPaused);
  connect(overlay_, &ScreenSelectionOverlay::stopRequested, this, &CaptureController::stopRequested);
  connect(overlay_, &ScreenSelectionOverlay::screenshotRequested, this, &CaptureController::saveScreenshot);
  connect(overlay_, &ScreenSelectionOverlay::screenshotSaveAsRequested, this, &CaptureController::saveAs);
  connect(overlay_, &ScreenSelectionOverlay::screenshotOcrRequested, this, [this](const QImage& image) {
    cancelSelection();
    emit ocrRequested(image);
  });
  connect(overlay_, &ScreenSelectionOverlay::colorPicked, this, [this](const QString& hex) {
    QApplication::clipboard()->setText(hex);
    cancelSelection();
    emit colorCopied(hex);
  });
  connect(overlay_, &ScreenSelectionOverlay::screenshotPinRequested, this,
          [this](const QImage& image, const QRect& globalRect) {
            cancelSelection();
            emit pinRequested(image, globalRect);
          });
  connect(overlay_, &ScreenSelectionOverlay::cancelled, this, [this] {
    if (recorder_.isActive()) recorder_.stop();
    cancelSelection();
  });
}

void CaptureController::cancelSelection() {
  pending_.stop();
  if (!overlay_) return;
  overlay_->hide();
  overlay_->deleteLater();
  overlay_ = nullptr;
}

void CaptureController::saveAs(const QImage& image) {
  if (overlay_->isLongScreenshot()) {
    const auto path = PinnedScreenshot::chooseDestination(overlay_);
    if (!path.isEmpty()) saveLongScreenshot(image, path, false);
    return;
  }
  const auto path = PinnedScreenshot::saveAs(overlay_, image);
  if (!path.isEmpty()) publishScreenshot(path, image, false);
}

void CaptureController::saveScreenshot(const QImage& shot) {
  if (shot.isNull()) return;
  QWidget* owner = overlay_ ? static_cast<QWidget*>(overlay_) : host_;
  const QString directory = screenshotDirectory();
  if (!QDir().mkpath(directory)) {
    QMessageBox::warning(owner, tr("Screenshot"),
                         tr("Unable to create the screenshot folder."));
    return;
  }
  const QString path = QDir(directory).filePath(
      QStringLiteral("AsterViewX Screenshot %1.png")
          .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss-zzz")));
  if (overlay_ && overlay_->isLongScreenshot()) {
    saveLongScreenshot(shot, path, true);
    return;
  }
  const QString error = ImageExport::write(shot, path);
  if (!error.isEmpty()) {
    QMessageBox::warning(owner, tr("Screenshot"), error);
    return;
  }
  publishScreenshot(path, shot, true);
}

void CaptureController::saveLongScreenshot(const QImage& image, const QString& path, bool copy) {
  const QPointer<ScreenSelectionOverlay> overlay(overlay_);
  overlay->hide();
  auto* writer = new ScreenshotWriter(image, path);
  connect(writer, &QThread::finished, this, [this, writer, overlay, copy] {
    if (!overlay || overlay != overlay_) return;
    if (!writer->error.isEmpty()) {
      overlay->show();
      overlay->raise();
      overlay->activateWindow();
      QMessageBox::warning(overlay, tr("Screenshot"), writer->error);
      return;
    }
    publishScreenshot(writer->path, writer->image, copy);
  });
  connect(writer, &QThread::finished, writer, &QObject::deleteLater);
  writer->start();
}

void CaptureController::publishScreenshot(const QString& path, const QImage& image, bool copy) {
  if (copy) QApplication::clipboard()->setImage(image);
  cancelSelection();
  emit screenshotSaved(path, copy);
}
