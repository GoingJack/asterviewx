#pragma once

#include <QString>

#include <memory>

// Small FFmpeg-backed GIF muxer shared by the platform capture backends. Frames
// are supplied in the native BGRA format emitted by the desktop capture APIs.
class GifEncoder final {
 public:
  GifEncoder(const QString& outputPath, int width, int height, int fps);
  ~GifEncoder();

  GifEncoder(const GifEncoder&) = delete;
  GifEncoder& operator=(const GifEncoder&) = delete;

  bool isReady() const;
  QString error() const;
  bool appendBgraFrame(const unsigned char* data, int bytesPerLine, qint64 tick = -1);
  bool finish();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
