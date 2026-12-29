#pragma once

#include "capture/source/RecordingAudio.h"
#include "capture/source/ScreenRecordOptions.h"

#include <QImage>
#include <QString>
#include <memory>

// Used only on the capture worker. The clock excludes pauses. Write packets
// with their actual presentation times even when the encoder drops a frame.
class RecordingWriter {
 public:
  RecordingWriter();
  ~RecordingWriter();
  bool open(const QString& destination, const QSize& size, const ScreenRecordOptions& options);
  void addAudio(const AudioBlock& block, qint64 startUs, qint64 minimumUs);
  bool append(const QImage& image, qint64 timeUs);
  bool finish(qint64 timeUs);
  QString error() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
