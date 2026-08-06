#include "VideoEngine.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QMimeData>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#ifdef Q_OS_WIN
#include <basetsd.h>
typedef SSIZE_T ssize_t;
#endif

extern "C" {
#include <libvlc.h>
#include <libvlc_renderer_discoverer.h>
#include <libvlc_media.h>
#include <libvlc_media_player.h>
#include <libvlc_events.h>
#include <libvlc_media_discoverer.h>
}

namespace {

unsigned alignTo(unsigned value, unsigned alignment) {
  return (value + alignment - 1) & ~(alignment - 1);
}

const char* const kVlcArguments[] = {
    "-I", "dummy", "--no-osd", "--no-stats", "--ignore-config",
    "--no-video-title-show", "--no-snapshot-preview", "--disable-screensaver",
    "--no-media-library"};

}  // namespace

VideoEngine::VideoEngine(QObject* parent) : QObject(parent) {
  qRegisterMetaType<VideoFramePtr>("VideoFramePtr");
  progressTimer_.setInterval(30);
  progressTimer_.setTimerType(Qt::PreciseTimer);
  connect(&progressTimer_, &QTimer::timeout, this, &VideoEngine::updateProgress);
}

VideoEngine::~VideoEngine() {
  close();
  if (instance_) {
    libvlc_release(instance_);
    instance_ = nullptr;
  }
}

bool VideoEngine::isReady() const { return player_ != nullptr; }

bool VideoEngine::isPlaying() const {
  return player_ && libvlc_media_player_is_playing(player_) != 0;
}

QString VideoEngine::currentFile() const { return currentFile_; }
qint64 VideoEngine::duration() const { return durationMs_; }
qint64 VideoEngine::time() const {
  return player_ ? static_cast<qint64>(libvlc_media_player_get_time(player_)) : 0;
}
float VideoEngine::fps() const { return fps_; }
int VideoEngine::volume() const { return volume_; }
VideoEngine::RenderMode VideoEngine::renderMode() const { return renderMode_; }
quint64 VideoEngine::frameGeneration() const { return frameGeneration_; }

bool VideoEngine::ensureInstance() {
  if (instance_) {
    return true;
  }

#ifdef ASTERVIEWX_DEFAULT_VLC_PLUGIN_PATH
  if (qEnvironmentVariableIsEmpty("VLC_PLUGIN_PATH")) {
    const QString bundledPlugins = QDir(QCoreApplication::applicationDirPath())
                                       .absoluteFilePath("../PlugIns/vlc");
    qputenv("VLC_PLUGIN_PATH",
            QFileInfo(bundledPlugins).isDir()
                ? QFile::encodeName(QDir::cleanPath(bundledPlugins))
                : QByteArray(ASTERVIEWX_DEFAULT_VLC_PLUGIN_PATH));
  }
#endif

  instance_ = libvlc_new(static_cast<int>(std::size(kVlcArguments)), kVlcArguments);
  if (!instance_) {
    emit errorOccurred(lastError(tr("Unable to initialize libVLC")));
    return false;
  }
  return true;
}

bool VideoEngine::load(const QString& filePath, RenderMode mode, WId nativeWindow) {
  if (!QFile::exists(filePath)) {
    emit loadFailed(tr("File does not exist: %1").arg(filePath));
    return false;
  }
  if (!ensureInstance()) {
    emit loadFailed(tr("libVLC initialization failed. Check VLC_PLUGIN_PATH."));
    return false;
  }

  releasePlayer();
  ++frameGeneration_;
  closing_ = false;
  currentFile_ = QFileInfo(filePath).absoluteFilePath();
  renderMode_ = mode;
  durationMs_ = 0;
  fps_ = 0.0f;
  firstFramePending_ = true;
  requestedFrameTimeMs_ = -1;

  const QByteArray mediaLocation = QUrl::fromLocalFile(currentFile_).toEncoded();
  media_ = libvlc_media_new_location(instance_, mediaLocation.constData());
  if (!media_) {
    const QString error = lastError(tr("Unable to create media"));
    emit loadFailed(error);
    return false;
  }

  // The callback renderer needs CPU-accessible I420 planes. VLC's dedicated
  // VideoToolbox decoder exposes CVPixelBuffers instead, and rotated phone
  // videos can fail in its transform chain before reaching our format
  // callback. Select libavcodec software decoding only for this renderer;
  // native-window playback can continue to use platform acceleration.
  if (mode == RenderMode::OpenGL) {
    libvlc_media_add_option(media_, ":codec=avcodec");
    libvlc_media_add_option(media_, ":avcodec-hw=none");
  }

  player_ = libvlc_media_player_new_from_media(media_);
  if (!player_) {
    const QString error = lastError(tr("Unable to create media player"));
    libvlc_media_release(media_);
    media_ = nullptr;
    emit loadFailed(error);
    return false;
  }

  attachEvents();
  if (mode == RenderMode::OpenGL) {
    libvlc_video_set_callbacks(player_, lockCallback, unlockCallback,
                               displayCallback, this);
    libvlc_video_set_format_callbacks(player_, formatCallback, cleanupCallback);
  } else {
#if defined(Q_OS_WIN)
    libvlc_media_player_set_hwnd(player_, reinterpret_cast<void*>(nativeWindow));
#elif defined(Q_OS_MACOS)
    libvlc_media_player_set_nsobject(player_, reinterpret_cast<void*>(nativeWindow));
#elif defined(Q_OS_LINUX)
    libvlc_media_player_set_xwindow(player_, static_cast<uint32_t>(nativeWindow));
#endif
  }

  libvlc_audio_set_volume(player_, volume_);
  emit loaded(currentFile_);
  return true;
}

void VideoEngine::close() {
  closing_ = true;
  progressTimer_.stop();
  releasePlayer();
  currentFile_.clear();
  durationMs_ = 0;
  fps_ = 0.0f;
  clearFrames();
}

void VideoEngine::releasePlayer() {
  if (!player_) {
    if (media_) {
      libvlc_media_release(media_);
      media_ = nullptr;
    }
    return;
  }

  progressTimer_.stop();
  detachEvents();
  if (renderMode_ == RenderMode::OpenGL) {
    libvlc_video_set_callbacks(player_, nullptr, nullptr, nullptr, nullptr);
    libvlc_video_set_format_callbacks(player_, nullptr, nullptr);
  }
  libvlc_media_player_stop(player_);
  libvlc_media_player_release(player_);
  player_ = nullptr;

  if (media_) {
    libvlc_media_release(media_);
    media_ = nullptr;
  }
  clearFrames();
}

void VideoEngine::play() {
  if (!player_) return;
  if (libvlc_media_player_play(player_) == -1) {
    emit errorOccurred(lastError(tr("Playback failed")));
    return;
  }
  progressTimer_.start();
}

void VideoEngine::playFrom(qint64 milliseconds) {
  if (!player_) return;
  milliseconds = std::max<qint64>(0, milliseconds);
  firstFramePending_ = true;
  requestedFrameTimeMs_ = milliseconds;
  play();
  setTime(milliseconds);
}

void VideoEngine::pause() {
  if (!player_) return;
  libvlc_media_player_set_pause(player_, 1);
  progressTimer_.start();
}

void VideoEngine::togglePause() {
  if (!player_) return;
  if (isPlaying()) {
    pause();
  } else {
    play();
  }
}

void VideoEngine::stop() {
  if (!player_) return;
  progressTimer_.stop();
  libvlc_media_player_stop(player_);
  emit positionChanged(0, durationMs_, 0.0);
}

void VideoEngine::setTime(qint64 milliseconds) {
  if (!player_) return;
  const qint64 maximum = durationMs_ > 0 ? durationMs_ : milliseconds;
  milliseconds = std::clamp<qint64>(milliseconds, 0, maximum);
  // VLC may flush a frame from the old position before the seek is applied.
  // Keep displayFrame() filtering until the player time reaches the target.
  requestedFrameTimeMs_ = milliseconds;
  libvlc_media_player_set_time(player_, static_cast<libvlc_time_t>(milliseconds));
  updateProgress();
}

void VideoEngine::setPosition(double normalizedPosition) {
  if (!player_) return;
  normalizedPosition = std::clamp(normalizedPosition, 0.0, 1.0);
  libvlc_media_player_set_position(player_, static_cast<float>(normalizedPosition));
  updateProgress();
}

void VideoEngine::setVolume(int volume) {
  volume_ = std::clamp(volume, 0, 100);
  if (volume_ > 0) volumeBeforeMute_ = volume_;
  if (player_) libvlc_audio_set_volume(player_, volume_);
}

void VideoEngine::toggleMute() {
  setVolume(volume_ == 0 ? std::max(1, volumeBeforeMute_) : 0);
}

void VideoEngine::previousFrame() {
  if (!player_) return;
  pause();
  const double frameMs = fps_ > 0.01f ? 1000.0 / fps_ : 40.0;
  setTime(time() - static_cast<qint64>(std::llround(frameMs)));
}

void VideoEngine::nextFrame() {
  if (!player_) return;
  pause();
  const double frameMs = fps_ > 0.01f ? 1000.0 / fps_ : 40.0;
  setTime(time() + static_cast<qint64>(std::llround(frameMs)));
}

bool VideoEngine::takeSnapshot(const QString& filePath) {
  if (!player_ || filePath.isEmpty()) return false;
  const QByteArray encoded = QFile::encodeName(filePath);
  const bool success = libvlc_video_take_snapshot(player_, 0, encoded.constData(), 0, 0) == 0;
  emit snapshotFinished(success, filePath);
  return success;
}

bool VideoEngine::captureFrameToClipboard() {
  if (!player_) return false;
  QTemporaryFile temporary(QDir::tempPath() + "/asterviewx-frame-XXXXXX.png");
  temporary.setAutoRemove(false);
  if (!temporary.open()) return false;
  const QString path = temporary.fileName();
  temporary.close();
  QFile::remove(path);

  const QByteArray encoded = QFile::encodeName(path);
  const bool snapshotOk =
      libvlc_video_take_snapshot(player_, 0, encoded.constData(), 0, 0) == 0;
  const QImage image(path);
  const bool imageOk = snapshotOk && !image.isNull();
  if (imageOk) QApplication::clipboard()->setImage(image);
  QFile::remove(path);
  emit snapshotFinished(imageOk, QString());
  return imageOk;
}

void* VideoEngine::lockCallback(void* opaque, void** planes) {
  return static_cast<VideoEngine*>(opaque)->lockFrame(planes);
}

void VideoEngine::unlockCallback(void*, void*, void* const*) {}

void VideoEngine::displayCallback(void* opaque, void* picture) {
  static_cast<VideoEngine*>(opaque)->displayFrame(picture);
}

unsigned VideoEngine::formatCallback(void** opaque,
                                     char* chroma,
                                     unsigned* width,
                                     unsigned* height,
                                     unsigned* pitches,
                                     unsigned* lines) {
  return static_cast<VideoEngine*>(*opaque)->configureFormat(
      chroma, width, height, pitches, lines);
}

void VideoEngine::cleanupCallback(void* opaque) {
  static_cast<VideoEngine*>(opaque)->clearFrames();
}

void VideoEngine::eventCallback(const libvlc_event_t* event, void* opaque) {
  if (!event || !opaque) return;
  auto* engine = static_cast<VideoEngine*>(opaque);
  const int eventType = static_cast<int>(event->type);
  QMetaObject::invokeMethod(engine, [engine, eventType] { engine->handleEvent(eventType); },
                            Qt::QueuedConnection);
}

void* VideoEngine::lockFrame(void** planes) {
  std::lock_guard<std::mutex> lock(frameMutex_);
  auto iterator = std::find_if(framePool_.begin(), framePool_.end(), [this](const auto& frame) {
    return frame.use_count() == 1 && inFlightFrames_.count(frame.get()) == 0;
  });

  if (iterator == framePool_.end()) {
    if (framePool_.empty()) return nullptr;
    auto frame = std::make_shared<VideoFrame>();
    frame->generation = frameGeneration_;
    frame->allocate(framePool_.front()->size.width(), framePool_.front()->size.height(),
                    framePool_.front()->pitches.data(), framePool_.front()->lines.data());
    framePool_.push_back(frame);
    iterator = std::prev(framePool_.end());
  }

  VideoFrame* frame = iterator->get();
  inFlightFrames_.insert(frame);
  for (int i = 0; i < 3; ++i) planes[i] = frame->planes[i].data();
  return frame;
}

void VideoEngine::displayFrame(void* picture) {
  std::shared_ptr<VideoFrame> frame;
  {
    std::lock_guard<std::mutex> lock(frameMutex_);
    auto iterator = std::find_if(framePool_.begin(), framePool_.end(),
                                 [picture](const auto& item) { return item.get() == picture; });
    if (iterator == framePool_.end()) return;
    frame = *iterator;
    inFlightFrames_.erase(frame.get());
  }
  const qint64 requestedTime = requestedFrameTimeMs_.load();
  if (requestedTime >= 0 && player_) {
    const qint64 currentTime = std::max<qint64>(0, libvlc_media_player_get_time(player_));
    // Starting or resuming VLC can flush a cached frame before the seek is
    // applied. Do not expose that stale frame or use it to satisfy the
    // pause-after-seek request.
    if (std::abs(currentTime - requestedTime) > 500) return;
    requestedFrameTimeMs_ = -1;
  }
  emit frameReady(frame->generation, std::const_pointer_cast<const VideoFrame>(frame));
  if (firstFramePending_) {
    firstFramePending_ = false;
    emit firstFrame(frame->generation);
  }
}

unsigned VideoEngine::configureFormat(char* chroma,
                                      unsigned* width,
                                      unsigned* height,
                                      unsigned* pitches,
                                      unsigned* lines) {
  std::memcpy(chroma, "I420", 4);
  // libVLC can report an aligned decoder surface here rather than the visible
  // video dimensions. Rendering that padded surface exposes its unused chroma
  // rows as a green edge, especially on macOS. Query the original video size
  // before allocating the I420 planes.
  if (player_) {
    unsigned visibleWidth = *width;
    unsigned visibleHeight = *height;
    if (libvlc_video_get_size(player_, 0, &visibleWidth, &visibleHeight) == 0 &&
        visibleWidth > 0 && visibleHeight > 0) {
      *width = visibleWidth;
      *height = visibleHeight;
    }

    // Phone videos are commonly stored as landscape-coded frames plus a
    // 90-degree display transform. The callback renderer receives the
    // transformed pixels, so its output buffer must use the transformed
    // dimensions as well; otherwise VLC scales a portrait frame into a
    // landscape surface and the picture looks stretched.
    libvlc_media_track_t** tracks = nullptr;
    const unsigned trackCount = media_ ? libvlc_media_tracks_get(media_, &tracks) : 0;
    for (unsigned i = 0; i < trackCount; ++i) {
      const libvlc_media_track_t* track = tracks[i];
      if (!track || track->i_type != libvlc_track_video || !track->video) continue;
      const libvlc_video_orient_t orientation = track->video->i_orientation;
      if (orientation == libvlc_video_orient_left_bottom ||
          orientation == libvlc_video_orient_right_top) {
        std::swap(*width, *height);
      }
      break;
    }
    if (tracks) libvlc_media_tracks_release(tracks, trackCount);
  }
  // I420 chroma planes require even dimensions. Extend an odd visible edge by
  // one pixel rather than allowing the U/V plane to be one row or column short.
  *width += *width & 1U;
  *height += *height & 1U;
  pitches[0] = alignTo(*width, 8);
  pitches[1] = alignTo(*width / 2, 8);
  pitches[2] = pitches[1];
  lines[0] = *height;
  lines[1] = *height / 2;
  lines[2] = lines[1];

  std::lock_guard<std::mutex> lock(frameMutex_);
  framePool_.clear();
  inFlightFrames_.clear();
  for (int i = 0; i < 3; ++i) {
    auto frame = std::make_shared<VideoFrame>();
    frame->generation = frameGeneration_;
    frame->allocate(*width, *height, pitches, lines);
    framePool_.push_back(std::move(frame));
  }
  return 3;
}

void VideoEngine::clearFrames() {
  std::lock_guard<std::mutex> lock(frameMutex_);
  inFlightFrames_.clear();
  framePool_.clear();
}

void VideoEngine::attachEvents() {
  if (!player_) return;
  libvlc_event_manager_t* manager = libvlc_media_player_event_manager(player_);
  const libvlc_event_e events[] = {
      libvlc_MediaPlayerOpening, libvlc_MediaPlayerPlaying,
      libvlc_MediaPlayerPaused, libvlc_MediaPlayerStopped,
      libvlc_MediaPlayerVout,
      libvlc_MediaPlayerEndReached, libvlc_MediaPlayerEncounteredError};
  for (auto event : events) libvlc_event_attach(manager, event, eventCallback, this);
}

void VideoEngine::detachEvents() {
  if (!player_) return;
  libvlc_event_manager_t* manager = libvlc_media_player_event_manager(player_);
  const libvlc_event_e events[] = {
      libvlc_MediaPlayerOpening, libvlc_MediaPlayerPlaying,
      libvlc_MediaPlayerPaused, libvlc_MediaPlayerStopped,
      libvlc_MediaPlayerVout,
      libvlc_MediaPlayerEndReached, libvlc_MediaPlayerEncounteredError};
  for (auto event : events) libvlc_event_detach(manager, event, eventCallback, this);
}

void VideoEngine::updateProgress() {
  if (!player_) return;
  const qint64 current = std::max<qint64>(0, libvlc_media_player_get_time(player_));
  const qint64 vlcDuration = libvlc_media_player_get_length(player_);
  if (vlcDuration > 0) durationMs_ = vlcDuration;
  if (fps_ <= 0.01f && media_) {
    libvlc_media_track_t** tracks = nullptr;
    const unsigned trackCount = libvlc_media_tracks_get(media_, &tracks);
    for (unsigned i = 0; i < trackCount; ++i) {
      const libvlc_media_track_t* track = tracks[i];
      if (track && track->i_type == libvlc_track_video && track->video &&
          track->video->i_frame_rate_den != 0) {
        fps_ = static_cast<float>(track->video->i_frame_rate_num) /
               static_cast<float>(track->video->i_frame_rate_den);
        break;
      }
    }
    if (tracks) libvlc_media_tracks_release(tracks, trackCount);
  }
  const double normalized = durationMs_ > 0
                                ? std::clamp(static_cast<double>(current) / durationMs_, 0.0, 1.0)
                                : 0.0;
  emit positionChanged(current, durationMs_, normalized);
}

void VideoEngine::handleEvent(int eventType) {
  if (closing_ || !player_) return;
  const auto type = static_cast<libvlc_event_e>(eventType);
  emit stateChanged(static_cast<int>(libvlc_media_player_get_state(player_)));
  if (type == libvlc_MediaPlayerPlaying) {
    progressTimer_.start();
    updateProgress();
  } else if (type == libvlc_MediaPlayerVout &&
             renderMode_ == RenderMode::NativeWindow && firstFramePending_) {
    firstFramePending_ = false;
    emit firstFrame(frameGeneration_);
  } else if (type == libvlc_MediaPlayerStopped) {
    progressTimer_.stop();
  } else if (type == libvlc_MediaPlayerEndReached) {
    progressTimer_.stop();
    emit playbackEnded();
  } else if (type == libvlc_MediaPlayerEncounteredError) {
    progressTimer_.stop();
    emit errorOccurred(lastError(tr("libVLC encountered a playback error")));
  }
}

QString VideoEngine::lastError(const QString& fallback) const {
  const char* message = libvlc_errmsg();
  return message ? QString::fromUtf8(message) : fallback;
}
