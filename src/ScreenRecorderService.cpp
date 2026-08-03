#include "ScreenRecorderService.h"

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)

class ScreenRecorderImpl {
 public:
  bool recording = false;
};

ScreenRecorderService::ScreenRecorderService(QObject* parent)
    : QObject(parent), impl_(std::make_unique<ScreenRecorderImpl>()) {}

ScreenRecorderService::~ScreenRecorderService() = default;

bool ScreenRecorderService::isRecording() const { return impl_->recording; }
bool ScreenRecorderService::isActive() const { return impl_->recording; }
ScreenRecorderService::State ScreenRecorderService::state() const {
  return impl_->recording ? State::Recording : State::Stopped;
}

bool ScreenRecorderService::requestScreenRecordingPermission(QString* error) {
  if (error) *error = tr("Screen recording is not supported on this platform.");
  return false;
}

bool ScreenRecorderService::start(QScreen*, const QRect&, const QString&, int, bool, WId) {
  emit recordingFailed(tr("Screen recording is not supported on this platform."));
  return false;
}

void ScreenRecorderService::stop() {}

#endif  // !Q_OS_MACOS && !Q_OS_WIN
