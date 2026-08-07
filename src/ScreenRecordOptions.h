#pragma once

struct ScreenRecordOptions {
  enum class Format { Mp4, Gif };

  Format format = Format::Mp4;
  bool fullScreen = false;
  bool showCursor = true;
  bool hideMainWindow = false;
  bool showCountdown = true;
  int fps = 30;
};
