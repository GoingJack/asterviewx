#pragma once

#include <QtGlobal>

#include <array>
#include <deque>
#include <vector>

struct AudioBlock {
  enum Input { System, Microphone };
  Input input = System;
  qint64 startUs = 0;  // First sample on the capture source's monotonic clock.
  int sampleRate = 0;
  std::vector<float> stereo;
};

// A timestamped stereo buffer with a shared read cursor. An idle loopback
// device can emit no packets at all. Fill the missing interval with silence
// instead of shifting later packets earlier in the recording.
class RecordingAudio {
 public:
  static constexpr int kRate = 48000;

  explicit RecordingAudio(bool mix) : gain_(mix ? 0.5f : 1.0f) {}
  void append(const AudioBlock& block, qint64 startUs, qint64 minimumUs = 0);
  void read(float* left, float* right, int count);
  qint64 position() const { return position_; }
  static qint64 samples(qint64 us) { return (us * kRate + 500000) / 1000000; }

 private:
  using Pair = std::array<float, 2>;
  std::array<std::deque<Pair>, 2> inputs_;
  qint64 position_ = 0;
  float gain_;
};
