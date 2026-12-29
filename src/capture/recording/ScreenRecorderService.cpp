#include "ScreenRecorderService.h"

#include "RecordingWriter.h"
#include "capture/source/ScreenCaptureSource.h"

#include <QMetaObject>
#include <QScreen>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

using State = ScreenRecorderService::State;

class ScreenRecorderImpl {
 public:
  explicit ScreenRecorderImpl(ScreenRecorderService* owner) : service(owner) {}
  ~ScreenRecorderImpl() {
    stop();
    if (worker.joinable()) worker.join();
  }

  State state() const {
    std::lock_guard<std::mutex> lock(mutex);
    return status;
  }

  bool start(std::unique_ptr<ScreenCaptureSource> source, const QString& path,
             ScreenRecordOptions options) {
    if (!source || path.isEmpty() || state() != State::Stopped) return false;
    if (worker.joinable()) worker.join();
    {
      std::lock_guard<std::mutex> lock(mutex);
      status = State::Starting;
      elapsed = 0;
      resumedAt = 0;
    }
    worker = std::thread([this, source = std::move(source), path, options]() mutable {
      QString error;
      bool saved = false;
      try {
        error = record(*source, path, options, saved);
      } catch (const std::exception& e) {
        error = QObject::tr("Screen capture failed: %1").arg(QString::fromUtf8(e.what()));
      } catch (...) {
        error = QObject::tr("Unexpected screen capture failure.");
      }
      source->close();
      source.reset();
      QMetaObject::invokeMethod(
          service,
          [this, saved, path, error] {
            {
              std::lock_guard<std::mutex> lock(mutex);
              status = State::Stopped;
            }
            if (!error.isEmpty())
              emit service->recordingFailed(error);
            else if (saved)
              emit service->recordingFinished(path);
            else
              emit service->recordingCancelled();
          },
          Qt::QueuedConnection);
    });
    return true;
  }

  void pause(bool pause) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (pause && status == State::Recording) {
        elapsed += captureTimeUs() - resumedAt;
        status = State::Paused;
      } else if (!pause && status == State::Paused) {
        resumedAt = captureTimeUs();
        status = State::Recording;
      } else
        return;
    }
    wake.notify_all();
    emit service->recordingPaused(pause);
  }

  void stop() {
    std::lock_guard<std::mutex> lock(mutex);
    if (status == State::Stopped || status == State::Stopping) return;
    if (status == State::Recording) elapsed += captureTimeUs() - resumedAt;
    status = State::Stopping;
    wake.notify_all();
  }

 private:
  QString record(ScreenCaptureSource& source, const QString& path,
                 const ScreenRecordOptions& options, bool& saved) {
    if (state() == State::Stopping) return {};
    QString error = source.open();
    if (!error.isEmpty()) return error;
    RecordingWriter writer;
    const qint64 waitingSince = captureTimeUs();
    const qint64 limit = qint64(options.limitSeconds()) * 1000000;
    const int fps = options.frameRate();
    QImage latest;
    qint64 tick = -1;
    qint64 duration = 0;
    for (;;) {
      QImage image;
      std::vector<AudioBlock> blocks;
      if (state() != State::Stopping) {
        error = source.poll(image, blocks);
        if (!error.isEmpty()) return error;
      }
      if (!image.isNull()) latest = std::move(image);
      if (state() == State::Starting) {
        if (latest.isNull()) {
          if (captureTimeUs() - waitingSince > 5000000)
            return QObject::tr("No screen frames received. Check screen recording permission.");
          std::unique_lock<std::mutex> lock(mutex);
          wake.wait_for(lock, std::chrono::milliseconds(10));
          continue;
        }
        if (!writer.open(path, latest.size(), options)) return writer.error();
        std::lock_guard<std::mutex> lock(mutex);
        if (status == State::Stopping) return {};
        resumedAt = captureTimeUs();
        status = State::Recording;
        QMetaObject::invokeMethod(
            service,
            [this] {
              if (state() == State::Recording) emit service->recordingStarted();
            },
            Qt::QueuedConnection);
      }
      State current;
      qint64 segmentStart, segmentTime;
      {
        std::lock_guard<std::mutex> lock(mutex);
        current = status;
        segmentStart = resumedAt;
        segmentTime = elapsed;
        duration = std::min(
            limit, elapsed + (current == State::Recording ? captureTimeUs() - resumedAt : 0));
      }
      if (current == State::Stopping || duration >= limit) break;
      if (current == State::Recording) {
        for (const auto& block : blocks)
          writer.addAudio(block, segmentTime + block.startUs - segmentStart, segmentTime);
        const qint64 slot = duration * fps / 1000000;
        if (slot > tick) {
          if (!writer.append(latest, duration)) return writer.error();
          tick = slot;
        }
      }
      const qint64 nextFrame = ((tick + 1) * 1000000 + fps - 1) / fps;
      // Account for conversion and encoding cost when scheduling the next
      // capture. Timestamps remain tied to active wall time if a frame stalls.
      const auto remaining = nextFrame - (segmentTime + captureTimeUs() - segmentStart);
      const auto delay =
          current == State::Paused
              ? 20000
              : std::clamp<qint64>(remaining, 500, options.hasAudio() ? 10000 : 100000);
      std::unique_lock<std::mutex> lock(mutex);
      wake.wait_for(lock, std::chrono::microseconds(delay),
                    [this, current] { return status != current; });
    }
    if (tick < 0) return {};
    {
      std::lock_guard<std::mutex> lock(mutex);
      status = State::Stopping;
    }
    if (!writer.finish(duration)) return writer.error();
    saved = true;
    return {};
  }

  ScreenRecorderService* service;
  mutable std::mutex mutex;
  std::condition_variable wake;
  State status = State::Stopped;
  std::thread worker;
  qint64 elapsed = 0;
  qint64 resumedAt = 0;
};

ScreenRecorderService::ScreenRecorderService(QObject* parent)
    : QObject(parent), impl_(std::make_unique<ScreenRecorderImpl>(this)) {
}
ScreenRecorderService::~ScreenRecorderService() = default;
bool ScreenRecorderService::isRecording() const {
  return state() == State::Recording;
}
bool ScreenRecorderService::isActive() const {
  return state() != State::Stopped;
}
ScreenRecorderService::State ScreenRecorderService::state() const {
  return impl_->state();
}

bool ScreenRecorderService::requestScreenRecordingPermission(QString* error) {
  return ScreenCaptureSource::checkPermission(error);
}

bool ScreenRecorderService::start(QScreen* screen, const QRect& area, const QString& path,
                                  const ScreenRecordOptions& options, WId overlay, WId toolbar) {
  if (!screen || area.width() < 2 || area.height() < 2 || isActive()) return false;
  return startSource(ScreenCaptureSource::create(screen, area, options, overlay, toolbar), path,
                     options);
}

bool ScreenRecorderService::startSource(std::unique_ptr<ScreenCaptureSource> source,
                                        const QString& path, const ScreenRecordOptions& options) {
  return impl_->start(std::move(source), path, options);
}

void ScreenRecorderService::setPaused(bool paused) {
  impl_->pause(paused);
}
void ScreenRecorderService::stop() {
  impl_->stop();
}
