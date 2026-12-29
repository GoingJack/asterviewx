#include "RecordingAudio.h"

#include <algorithm>
#include <cmath>

void RecordingAudio::append(const AudioBlock& block, qint64 startUs, qint64 minimumUs) {
  const int rate = block.sampleRate;
  const int frames = static_cast<int>(block.stereo.size() / 2);
  if (rate <= 0 || frames <= 0 || startUs < -10000000) return;
  auto& stream = inputs_[block.input];
  qint64 start = samples(startUs);
  const qint64 end = position_ + static_cast<qint64>(stream.size());
  // Compensate small rounding errors from the device clock. Larger gaps
  // represent discontinuities, device delays, or an idle loopback endpoint.
  if (!stream.empty() && std::abs(start - end) <= kRate / 500) start = end;
  const qint64 first = std::max({end, start, samples(minimumUs)});
  const qint64 count = (static_cast<qint64>(frames) * kRate + rate / 2) / rate;
  if (first >= start + count || first > position_ + kRate * 5) return;
  stream.resize(static_cast<size_t>(first - position_), Pair{});
  for (qint64 i = first - start; i < count; ++i) {
    const double offset = static_cast<double>(i) * rate / kRate;
    const int a = std::min(static_cast<int>(offset), frames - 1);
    const int b = std::min(a + 1, frames - 1);
    const float fraction = static_cast<float>(offset - a);
    Pair sample{};
    for (int channel = 0; channel < 2; ++channel) {
      const float left = block.stereo[a * 2 + channel];
      const float right = block.stereo[b * 2 + channel];
      sample[channel] = left + (right - left) * fraction;
    }
    stream.push_back(sample);
  }
}

void RecordingAudio::read(float* left, float* right, int count) {
  for (int i = 0; i < count; ++i) {
    Pair mixed{};
    for (auto& stream : inputs_) {
      if (stream.empty()) continue;
      const auto sample = stream.front();
      stream.pop_front();
      for (int ch = 0; ch < 2; ++ch)
        if (std::isfinite(sample[ch])) mixed[ch] += sample[ch];
    }
    left[i] = std::clamp(mixed[0] * gain_, -1.0f, 1.0f);
    right[i] = std::clamp(mixed[1] * gain_, -1.0f, 1.0f);
  }
  position_ += count;
}
