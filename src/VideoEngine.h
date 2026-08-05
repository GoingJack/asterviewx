#pragma once

#include "VideoFrame.h"

#include <QObject>
#include <QTimer>
#include <QWidget>

#include <memory>
#include <atomic>
#include <mutex>
#include <unordered_set>
#include <vector>

struct libvlc_event_t;
struct libvlc_instance_t;
struct libvlc_media_t;
struct libvlc_media_player_t;

class VideoEngine final : public QObject {
  Q_OBJECT

 public:
  enum class RenderMode { NativeWindow, OpenGL };
  Q_ENUM(RenderMode)

  explicit VideoEngine(QObject* parent = nullptr);
  ~VideoEngine() override;

  bool isReady() const;
  bool isPlaying() const;
  QString currentFile() const;
  qint64 duration() const;
  qint64 time() const;
  float fps() const;
  int volume() const;
  RenderMode renderMode() const;
  quint64 frameGeneration() const;

  bool load(const QString& filePath, RenderMode mode, WId nativeWindow = 0);
  void close();

 public slots:
  void play();
  // Decodes just enough data to paint the first frame, then pauses. This is
  // used when restoring the last selected video without auto-play.
  void previewFirstFrame();
  void pause();
  void togglePause();
  void stop();
  void setTime(qint64 milliseconds);
  void setPosition(double normalizedPosition);
  void setVolume(int volume);
  void toggleMute();
  void previousFrame();
  void nextFrame();
  bool takeSnapshot(const QString& filePath);
  bool captureFrameToClipboard();

 signals:
  void loaded(const QString& filePath);
  void loadFailed(const QString& error);
  void stateChanged(int state);
  void positionChanged(qint64 timeMs, qint64 durationMs, double normalizedPosition);
  void frameReady(quint64 generation, VideoFramePtr frame);
  void firstFrame(quint64 generation);
  void playbackEnded();
  void snapshotFinished(bool success, const QString& filePath);
  void errorOccurred(const QString& message);

 private:
  static void* lockCallback(void* opaque, void** planes);
  static void unlockCallback(void* opaque, void* picture, void* const* planes);
  static void displayCallback(void* opaque, void* picture);
  static unsigned formatCallback(void** opaque,
                                 char* chroma,
                                 unsigned* width,
                                 unsigned* height,
                                 unsigned* pitches,
                                 unsigned* lines);
  static void cleanupCallback(void* opaque);
  static void eventCallback(const libvlc_event_t* event, void* opaque);

  void* lockFrame(void** planes);
  void displayFrame(void* picture);
  unsigned configureFormat(char* chroma,
                           unsigned* width,
                           unsigned* height,
                           unsigned* pitches,
                           unsigned* lines);
  void clearFrames();
  void attachEvents();
  void detachEvents();
  void updateProgress();
  void handleEvent(int eventType);
  QString lastError(const QString& fallback) const;
  bool ensureInstance();
  void releasePlayer();

  libvlc_instance_t* instance_ = nullptr;
  libvlc_media_t* media_ = nullptr;
  libvlc_media_player_t* player_ = nullptr;

  QString currentFile_;
  RenderMode renderMode_ = RenderMode::OpenGL;
  QTimer progressTimer_;
  qint64 durationMs_ = 0;
  float fps_ = 0.0f;
  int volume_ = 90;
  int volumeBeforeMute_ = 90;
  bool firstFramePending_ = true;
  quint64 frameGeneration_ = 0;
  std::atomic_bool pauseAfterFirstFrame_{false};
  bool closing_ = false;

  std::mutex frameMutex_;
  std::vector<std::shared_ptr<VideoFrame>> framePool_;
  std::unordered_set<VideoFrame*> inFlightFrames_;
};
