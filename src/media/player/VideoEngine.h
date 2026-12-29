#pragma once

#include "media/VideoFrame.h"

#include <QObject>
#include <QTimer>
#include <QVector>
#include <QtGui/qwindowdefs.h>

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
  enum class State { Playing, Paused, Stopped, Ended, Error };
  Q_ENUM(State)
  enum class RenderMode { NativeWindow, OpenGL };
  Q_ENUM(RenderMode)

  explicit VideoEngine(QObject* parent = nullptr);
  ~VideoEngine() override;

  bool isReady() const;
  bool isPlaying() const;
  QString currentFile() const;
  qint64 duration() const;
  qint64 time() const;
  int volume() const;
  RenderMode renderMode() const;
  quint64 frameGeneration() const;

  enum class TrackType { Audio, Subtitle };
  struct Track {
    int id;
    QString label;
  };

  float playbackRate() const { return playbackRate_; }
  bool setPlaybackRate(float rate);
  QVector<Track> tracks(TrackType type) const;
  int selectedTrack(TrackType type) const;
  bool selectTrack(TrackType type, int id);
  bool addSubtitle(const QString& path);
  QImage nativeSnapshot() const;

  bool load(const QString& filePath, RenderMode mode, WId nativeWindow = 0);
  void close();

 public slots:
  void play();
  void playFrom(qint64 milliseconds);
  void pause();
  void togglePause();
  void stop();
  void setTime(qint64 milliseconds);
  void setVolume(int volume);
  void toggleMute();

 signals:
  void loaded(const QString& filePath);
  void loadFailed(const QString& error);
  void stateChanged(State state);
  void positionChanged(qint64 timeMs, qint64 durationMs);
  void frameReady(quint64 generation, VideoFramePtr frame);
  void firstFrame(quint64 generation);
  void playbackEnded();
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
  void deliverLatestFrame();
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
  int volume_ = 90;
  int volumeBeforeMute_ = 90;
  float playbackRate_ = 1.0f;
  std::atomic_bool firstFramePending_{true};
  bool nativeOutputReady_ = false;
  std::atomic<qint64> playbackTimeMs_{0};
  std::atomic<quint64> frameGeneration_{0};
  std::atomic<qint64> seekDeadlineMs_{0};
  std::atomic<qint64> requestedFrameTimeMs_{-1};
  bool closing_ = false;

  std::mutex frameMutex_;
  VideoFramePtr latestFrame_;
  bool deliveryPending_ = false;
  std::vector<std::shared_ptr<VideoFrame>> framePool_;
  std::unordered_set<VideoFrame*> inFlightFrames_;
};
