#include "capture/recording/ScreenRecorderService.h"
#include "TestCapture.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QTimer>
#include <array>

// This opt-in test takes just over ten real minutes. It never accesses the
// desktop or devices. Keep the resulting files for independent decoding.
class RecorderSoak : public QObject {
 public:
  void start(const QString& folder, bool timingOnly) {
    root_.setPath(folder);
    expected_ = timingOnly ? recorders_.size() - 1 : recorders_.size();
    if (!timingOnly) begin(0, TestCapture::Sync, "sync", false, 600);
    begin(1, TestCapture::Static, "static", false, 60);
    begin(2, TestCapture::Motion, "motion", false, 60);
    begin(3, TestCapture::Stall, "stall", false, 60);
    begin(4, TestCapture::Static, "static", true, 60);
    begin(5, TestCapture::Motion, "motion", true, 60);
    begin(6, TestCapture::Stall, "stall", true, 60);
    QTimer::singleShot(timingOnly ? 90000 : 660000, this, [] { QCoreApplication::exit(3); });
  }

 private:
  void begin(int i, TestCapture::Mode mode, const QString& name, bool gif, int seconds) {
    ScreenRecordOptions options;
    options.format = gif ? ScreenRecordOptions::Format::Gif : ScreenRecordOptions::Format::Mp4;
    options.microphone = options.systemAudio = mode == TestCapture::Sync;
    options.fps = mode == TestCapture::Stall ? 60 : 30;
    const auto path = root_.filePath(name + (gif ? ".gif" : ".mp4"));
    auto* recorder = &recorders_[i];
    connect(recorder, &ScreenRecorderService::recordingStarted, this, [recorder, seconds, path] {
      qInfo() << "Started" << path;
      if (seconds > 60) {
        QTimer::singleShot(120000, Qt::PreciseTimer, recorder,
                           [recorder] { recorder->setPaused(true); });
        QTimer::singleShot(123000, Qt::PreciseTimer, recorder,
                           [recorder] { recorder->setPaused(false); });
      }
      QTimer::singleShot((seconds + (seconds > 60 ? 3 : 0)) * 1000, Qt::PreciseTimer, recorder,
                         &ScreenRecorderService::stop);
    });
    connect(recorder, &ScreenRecorderService::recordingFinished, this, [this](const QString& file) {
      qInfo() << "Finished" << file;
      if (++done_ == expected_) QCoreApplication::quit();
    });
    connect(recorder, &ScreenRecorderService::recordingFailed, this, [path](const QString& error) {
      qCritical() << path << error;
      QCoreApplication::exit(2);
    });
    connect(recorder, &ScreenRecorderService::recordingCancelled, this,
            [] { QCoreApplication::exit(4); });
    if (!recorder->startSource(std::make_unique<TestCapture>(mode), path, options))
      QCoreApplication::exit(5);
  }
  std::array<ScreenRecorderService, 7> recorders_;
  size_t done_ = 0, expected_ = 0;
  QDir root_;
};

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  const auto args = app.arguments();
  const bool timingOnly = args.size() == 3 && args.at(1) == "--timing-only";
  if ((!timingOnly && args.size() != 2) || args.last().startsWith("--") ||
      !QDir().mkpath(args.last()))
    return 1;
  RecorderSoak test;
  QTimer::singleShot(0, &test, [&] { test.start(args.last(), timingOnly); });
  return app.exec();
}
