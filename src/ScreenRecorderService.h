#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QtGui/qwindowdefs.h>

#include <memory>

class QScreen;
class ScreenRecorderImpl;

// Owns one recording session.  Coordinates passed to start() are logical
// screen coordinates; the platform implementation converts them to pixels.
class ScreenRecorderService final : public QObject {
  Q_OBJECT

 public:
  enum class State { Stopped, Starting, Recording, Stopping };

  explicit ScreenRecorderService(QObject* parent = nullptr);
  ~ScreenRecorderService() override;

  bool isRecording() const;
  bool isActive() const;
  State state() const;
  bool requestScreenRecordingPermission(QString* error = nullptr);
  bool start(QScreen* screen, const QRect& logicalScreenRect,
             const QString& outputPath, int fps = 30, bool showCursor = true,
             WId excludedOverlayWindow = 0);

 public slots:
  void stop();

 signals:
  void recordingStarted();
  void recordingFinished(const QString& outputPath);
  void recordingCancelled();
  void recordingFailed(const QString& message);

 private:
  std::unique_ptr<ScreenRecorderImpl> impl_;
};
