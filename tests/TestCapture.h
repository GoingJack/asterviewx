#pragma once

#include "capture/source/ScreenCaptureSource.h"

#include <QThread>

// Generates local, timestamped signals without accessing a display, sound
// card or microphone. The white flash and two channels start together every
// five seconds. The channels are distinct so a missing input is detectable.
class TestCapture final : public ScreenCaptureSource {
 public:
  enum Mode { Static, Motion, Stall, Sync, Fail };
  explicit TestCapture(Mode mode, QSize size = {320, 180}) : mode_(mode), size_(size) {}

  QString open() override {
    start_ = captureTimeUs();
    return {};
  }

  QString poll(QImage& image, std::vector<AudioBlock>& audio) override {
    if (mode_ == Stall && ++polls_ % 23 == 0) QThread::msleep(180);
    const qint64 time = captureTimeUs() - start_;
    if (mode_ == Fail && time > 300000) return QStringLiteral("Simulated device failure");
    if (mode_ == Static && sent_) return {};
    sent_ = true;
    image = QImage(size_, QImage::Format_RGB32);
    image.fill(mode_ == Static ? Qt::green : Qt::black);
    if (mode_ == Motion || mode_ == Stall) {
      const int x = int(time / 6000) % size_.width();
      for (int y = 20; y < size_.height() - 20; ++y) image.setPixel(x, y, qRgb(245, 210, 50));
    }
    if (mode_ == Sync) {
      const qint64 index = time % 5000000;
      if (index >= 1000000 && index < 1200000) image.fill(Qt::white);
      for (auto input : {AudioBlock::System, AudioBlock::Microphone}) {
        const int rate = input == AudioBlock::System ? 48000 : 44100;
        qint64& cursor = input == AudioBlock::System ? system_ : mic_;
        const qint64 end = time * rate / 1000000;
        AudioBlock block;
        block.input = input;
        block.sampleRate = rate;
        block.startUs = start_ + cursor * 1000000 / rate;
        for (; cursor < end; ++cursor) {
          const qint64 us = (cursor * 1000000 / rate) % 5000000;
          const float sample =
              us >= 1000000 && us < 1200000 ? (cursor / 30 % 2 ? 0.4f : -0.4f) : 0.0f;
          block.stereo.push_back(input == AudioBlock::System ? sample : 0);
          block.stereo.push_back(input == AudioBlock::Microphone ? sample : 0);
        }
        audio.push_back(std::move(block));
      }
    }
    return {};
  }

  void close() override {}

 private:
  Mode mode_;
  QSize size_;
  qint64 start_ = 0, mic_ = 0, system_ = 0;
  bool sent_ = false;
  int polls_ = 0;
};
