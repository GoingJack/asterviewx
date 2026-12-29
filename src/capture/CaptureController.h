#pragma once

#include "screenshot/ScreenshotSize.h"

#include <QObject>
#include <QRect>
#include <QStringList>
#include <QTimer>

class QImage;
class QScreen;
class QWidget;
class ScreenRecorderService;
struct ScreenRecordOptions;
class ScreenSelectionOverlay;

// Owns the independent selection window and coordinates capture and export.
// The host decides how to present results and when to hide or restore itself.
class CaptureController final : public QObject {
  Q_OBJECT
  friend class DesktopTests;

 public:
  CaptureController(QWidget* host, ScreenRecorderService& recorder);
  ~CaptureController() override;

  static QString screenshotDirectory();
  static QString recordingDirectory();
  static QStringList recordingLocations();

  bool screenshotPending() const { return pending_.isActive(); }
  bool selecting() const { return screenshotPending() || overlay_; }
  bool busy() const;
  ScreenSelectionOverlay* overlay() const { return overlay_; }
  void scheduleScreenshot(bool dismissingPopup, ScreenshotUnit unit);
  void configureRecording();
  void cancelSelection();

 signals:
  void screenshotSaved(const QString& path, bool copied);
  void ocrRequested(const QImage& image);
  void pinRequested(const QImage& image, const QRect& geometry);
  void colorCopied(const QString& hex);
  void recordingStarting(bool hideMainWindow);
  void recordingStartFailed();
  void stopRequested();
  void recordingSaved(const QString& path, bool gif);
  void locationsChanged(const QStringList& directories);

 private:
  void grabDesktop();
  void createOverlay();
  void startRecording(QScreen* screen, const QRect& screenRect, const ScreenRecordOptions& options);
  void recordingFinished(const QString& path);
  void saveScreenshot(const QImage& image);
  void saveAs(const QImage& image);
  void saveLongScreenshot(const QImage& image, const QString& path, bool copy);
  void publishScreenshot(const QString& path, const QImage& image, bool copy);

  QWidget* const host_;
  ScreenRecorderService& recorder_;
  QTimer pending_;
  ScreenshotUnit unit_ = ScreenshotUnit::Points;
  ScreenSelectionOverlay* overlay_ = nullptr;
};
