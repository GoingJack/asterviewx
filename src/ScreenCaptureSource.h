#pragma once

#include "RecordingAudio.h"
#include "ScreenRecordOptions.h"

#include <QImage>
#include <QtMath>
#include <QRect>
#include <QString>
#include <QtGui/qwindowdefs.h>

#include <chrono>
#include <memory>
#include <vector>

class QScreen;

// Platform-independent timestamps for both endpoints and video. Conversion
// to active time (subtract pauses) is done exactly once in the recorder.
inline qint64 captureTimeUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

class ScreenCaptureSource {
 public:
  virtual ~ScreenCaptureSource() = default;

  // Platform-specific screen and window handles are collected on the GUI
  // thread. No QWidget or QScreen access is permitted on the worker.
  static bool checkPermission(QString* error);
#ifdef Q_OS_WIN
  static bool excludeWindows(WId overlay, WId toolbar);
#endif
  static std::unique_ptr<ScreenCaptureSource> create(QScreen* screen, const QRect& logicalArea,
                                                     const ScreenRecordOptions& options,
                                                     WId overlay, WId toolbar);

  // open, poll and close run on one worker thread. A null image means that
  // the desktop hasn't changed. Repeating the last frame preserves duration.
  virtual QString open() = 0;
  virtual QString poll(QImage& image, std::vector<AudioBlock>& audio) = 0;
  virtual void close() = 0;

  // Set before open() for still images. Preserve the original screenshot's
  // native selection, including odd dimensions and exact control boundaries.
  void setPixelCrop(QRect pixels) { pixelCrop_ = pixels; }

  static QRect physicalArea(const QRect& logical, const QSize& display, const QSize& pixels) {
    if (logical.isEmpty() || display.isEmpty() || pixels.isEmpty()) return {};
    const double sx = double(pixels.width()) / display.width();
    const double sy = double(pixels.height()) / display.height();
    // Round edges inward, then use even dimensions for NV12 / I420.
    const int left = qCeil(logical.x() * sx);
    const int top = qCeil(logical.y() * sy);
    const int right = qFloor((logical.x() + logical.width()) * sx + 0.0001);
    const int bottom = qFloor((logical.y() + logical.height()) * sy + 0.0001);
    const QRect area =
        QRect(left, top, right - left, bottom - top).intersected(QRect(QPoint(), pixels));
    return QRect(area.topLeft(), QSize(area.width() & ~1, area.height() & ~1));
  }

 protected:
  QRect captureArea(const QRect& logical, const QSize& display, const QSize& pixels) const {
    if (pixelCrop_.isEmpty()) return physicalArea(logical, display, pixels);
    return QRect(QPoint(), pixels).contains(pixelCrop_) ? pixelCrop_ : QRect();
  }

 private:
  QRect pixelCrop_;
};
