#pragma once

#include "capture/source/ScreenRecordOptions.h"

#include <QObject>
#include <QRect>
#include <QtGui/qwindowdefs.h>

#include <memory>

class QScreen;
class ScreenCaptureSource;
class ScreenRecorderImpl;

class ScreenRecorderService final : public QObject {
  Q_OBJECT
  friend class MediaTests;
  friend class DesktopTests;
  friend class RecorderSoak;

 public:
  enum class State { Stopped, Starting, Recording, Paused, Stopping };

  explicit ScreenRecorderService(QObject* parent = nullptr);
  ~ScreenRecorderService() override;

  bool isRecording() const;
  bool isActive() const;
  State state() const;
  bool requestScreenRecordingPermission(QString* error = nullptr);
  bool start(QScreen* screen, const QRect& logicalScreenRect, const QString& outputPath,
             const ScreenRecordOptions& options, WId overlay = 0, WId toolbar = 0);

 public slots:
  void setPaused(bool paused);
  void stop();

 signals:
  void recordingStarted();
  void recordingPaused(bool paused);
  void recordingFinished(const QString& outputPath);
  void recordingCancelled();
  void recordingFailed(const QString& message);

 private:
  bool startSource(std::unique_ptr<ScreenCaptureSource> source, const QString& outputPath,
                   const ScreenRecordOptions& options);
  std::unique_ptr<ScreenRecorderImpl> impl_;
};
