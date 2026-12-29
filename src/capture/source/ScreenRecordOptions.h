#pragma once

#include <QString>

struct ScreenRecordOptions {
  enum class Format { Mp4, Gif };

  Format format = Format::Mp4;
  bool fullScreen = false;
  bool showCursor = true;
  bool hideMainWindow = false;
  bool showCountdown = true;
  int fps = 30;
  bool systemAudio = false;
  bool microphone = false;
  QString outputDirectory;

  bool gif() const { return format == Format::Gif; }
  bool hasAudio() const { return !gif() && (systemAudio || microphone); }
  int frameRate() const { return gif() ? 10 : (fps == 60 ? 60 : 30); }
  int limitSeconds() const { return gif() ? 180 : 1800; }
};
