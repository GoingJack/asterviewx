#include "VideoEngine.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QTemporaryDir>
#include <chrono>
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

qint64 monotonicMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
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

  if (qEnvironmentVariableIsEmpty("VLC_PLUGIN_PATH")) {
    const QDir runtime(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
    const auto bundled = runtime.absoluteFilePath("../PlugIns/vlc");
    // The official macOS VLC bundle keeps its plugins in a flat directory.
    const bool hasPlugins = QDir(bundled).exists("libdummy_plugin.dylib") ||
                            QDir(bundled).exists("codec");
#else
    const auto bundled = runtime.absoluteFilePath("plugins");
    const bool hasPlugins = QFileInfo(QDir(bundled).filePath("codec")).isDir();
#endif
    if (hasPlugins) {
      qputenv("VLC_PLUGIN_PATH", QDir::cleanPath(bundled).toUtf8());
    }
#ifdef ASTERVIEWX_DEFAULT_VLC_PLUGIN_PATH
    else {
      qputenv("VLC_PLUGIN_PATH", QByteArray(ASTERVIEWX_DEFAULT_VLC_PLUGIN_PATH));
    }
#endif
  }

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
  nativeOutputReady_ = false;
  playbackTimeMs_ = 0;
  requestedFrameTimeMs_ = -1;

  const QByteArray mediaLocation = QUrl::fromLocalFile(currentFile_).toEncoded();
  media_ = libvlc_media_new_location(instance_, mediaLocation.constData());
  if (!media_) {
    const QString error = lastError(tr("Unable to create media"));
    emit loadFailed(error);
    return false;
  }

  // The callback renderer needs CPU-accessible I420 planes. Disable hardware
  // acceleration in VLC's avcodec module because VideoToolbox exposes
  // CVPixelBuffers instead. Do not force the avcodec module itself: VLC also
  // ships dedicated software decoders such as dav1d, which is required for
  // AV1 streams that VideoToolbox cannot decode on the current Mac.
  if (mode == RenderMode::OpenGL) {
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
  libvlc_media_player_set_rate(player_, playbackRate_);
  emit loaded(currentFile_);
  return true;
}

void VideoEngine::close() {
  closing_ = true;
  ++frameGeneration_;
  requestedFrameTimeMs_ = -1;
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
  // Stop joins VLC's video threads. Keep their callback target intact until
  // the final unlock/cleanup callbacks have run.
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
  seekDeadlineMs_ = monotonicMs() + 1500;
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
  const qint64 maximum = durationMs_ > 0 ? durationMs_ - 1 : std::max<qint64>(milliseconds, 0);
  milliseconds = std::clamp<qint64>(milliseconds, 0, maximum);
  // VLC may flush a frame from the old position before the seek is applied.
  // Keep displayFrame() filtering until the player time reaches the target.
  seekDeadlineMs_ = monotonicMs() + 1500;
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

bool VideoEngine::setPlaybackRate(float rate) {
  if (rate < 0.5f || rate > 2.0f || !std::isfinite(rate)) return false;
  if (player_ && libvlc_media_player_set_rate(player_, rate) != 0) return false;
  playbackRate_ = rate;
  return true;
}

QVector<VideoEngine::Track> VideoEngine::tracks(TrackType type) const {
  QVector<Track> result;
  if (!player_) return result;
  auto* list = type == TrackType::Audio ? libvlc_audio_get_track_description(player_)
                                       : libvlc_video_get_spu_description(player_);
  for (auto* entry = list; entry; entry = entry->p_next) {
    const QString label = entry->i_id == -1 ? tr("Off") :
        entry->psz_name ? QString::fromUtf8(entry->psz_name) : tr("Track %1").arg(entry->i_id);
    result.push_back({entry->i_id, label});
  }
  if (list) libvlc_track_description_list_release(list);
  return result;
}

int VideoEngine::selectedTrack(TrackType type) const {
  if (!player_) return -1;
  return type == TrackType::Audio ? libvlc_audio_get_track(player_) : libvlc_video_get_spu(player_);
}

bool VideoEngine::selectTrack(TrackType type, int id) {
  if (!player_) return false;
  return (type == TrackType::Audio ? libvlc_audio_set_track(player_, id)
                                   : libvlc_video_set_spu(player_, id)) == 0;
}

bool VideoEngine::addSubtitle(const QString& path) {
  if (!player_ || !QFileInfo(path).isFile()) return false;
  const QByteArray url = QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toEncoded();
  return libvlc_media_player_add_slave(player_, libvlc_media_slave_type_subtitle,
                                      url.constData(), true) == 0;
}

QImage VideoEngine::nativeSnapshot() const {
  if (!player_) return {};
  QTemporaryDir temporary;
  if (!temporary.isValid()) return {};
  const QString path = temporary.filePath(QStringLiteral("frame.png"));
  if (libvlc_video_take_snapshot(player_, 0, path.toUtf8().constData(), 0, 0) != 0) return {};
  return QImage(path);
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
  const quint64 generation = engine->frameGeneration();
  QMetaObject::invokeMethod(engine, [engine, eventType, generation] {
    if (generation == engine->frameGeneration()) engine->handleEvent(eventType);
  }, Qt::QueuedConnection);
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
    const QSize size = framePool_.front()->size;
    if (!frame->allocate(size.width(), size.height())) return nullptr;
    framePool_.push_back(frame);
    iterator = std::prev(framePool_.end());
  }

  VideoFrame* frame = iterator->get();
  inFlightFrames_.insert(frame);
  for (int i = 0; i < 3; ++i) planes[i] = frame->planes[i].get();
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
  qint64 requestedTime = requestedFrameTimeMs_.load();
  if (requestedTime >= 0) {
    // Do not call back into VLC from its display thread while the main
    // thread may be waiting for playback to stop.
    const qint64 currentTime = playbackTimeMs_.load();
    // Starting or resuming VLC can flush a cached frame before the seek is
    // applied. Do not expose that stale frame or use it to satisfy the
    // pause-after-seek request.
    if (std::abs(currentTime - requestedTime) > 500 && monotonicMs() < seekDeadlineMs_) return;
    if (!requestedFrameTimeMs_.compare_exchange_strong(requestedTime, -1)) return;
  }
  {
    std::lock_guard<std::mutex> lock(frameMutex_);
    // One pending delivery bounds memory even during slow UI operations.
    // Backlogged queued signals would otherwise retain every decoded frame.
    latestFrame_ = std::move(frame);
    if (deliveryPending_) return;
    deliveryPending_ = true;
  }
  QMetaObject::invokeMethod(this, &VideoEngine::deliverLatestFrame, Qt::QueuedConnection);
}

void VideoEngine::deliverLatestFrame() {
  VideoFramePtr frame;
  {
    std::lock_guard<std::mutex> lock(frameMutex_);
    frame = std::move(latestFrame_);
    deliveryPending_ = false;
  }
  if (!frame || closing_ || !player_ || frame->generation != frameGeneration()) return;
  emit frameReady(frame->generation, frame);
  if (firstFramePending_.exchange(false)) emit firstFrame(frame->generation);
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
  std::lock_guard<std::mutex> lock(frameMutex_);
  framePool_.clear();
  inFlightFrames_.clear();
  for (int i = 0; i < 3; ++i) {
    auto frame = std::make_shared<VideoFrame>();
    frame->generation = frameGeneration_;
    if (!frame->allocate(*width, *height)) {
      framePool_.clear();
      return 0;
    }
    framePool_.push_back(std::move(frame));
  }
  const auto& layout = *framePool_.front();
  std::copy(layout.pitches.begin(), layout.pitches.end(), pitches);
  std::copy(layout.lines.begin(), layout.lines.end(), lines);
  return 3;
}

void VideoEngine::clearFrames() {
  std::lock_guard<std::mutex> lock(frameMutex_);
  latestFrame_.reset();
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
  playbackTimeMs_ = current;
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
  if (renderMode_ == RenderMode::NativeWindow && nativeOutputReady_ && firstFramePending_) {
    const auto target = requestedFrameTimeMs_.load();
    if (target < 0 || std::abs(current - target) <= 500 || monotonicMs() >= seekDeadlineMs_) {
      requestedFrameTimeMs_ = -1;
      firstFramePending_ = false;
      emit firstFrame(frameGeneration());
    }
  }
}

void VideoEngine::handleEvent(int eventType) {
  if (closing_ || !player_) return;
  const auto type = static_cast<libvlc_event_e>(eventType);
  emit stateChanged(static_cast<int>(libvlc_media_player_get_state(player_)));
  if (type == libvlc_MediaPlayerPlaying) {
    progressTimer_.start();
    updateProgress();
  } else if (type == libvlc_MediaPlayerVout && renderMode_ == RenderMode::NativeWindow) {
    nativeOutputReady_ = libvlc_media_player_has_vout(player_) > 0;
    updateProgress();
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
