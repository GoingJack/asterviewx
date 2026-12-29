#include "SpeechFocus.h"

extern "C" {
#include <libavutil/tx.h>
}

#include <algorithm>
#include <array>
#include <cmath>

namespace SpeechFocus {
namespace {
constexpr int size = 512, hop = size / 2, bins = hop + 1;
constexpr int block = 32;
using Spectrum = std::array<AVComplexFloat, bins>;

struct Transform {
  AVTXContext* context = nullptr;
  av_tx_fn run = nullptr;
  ~Transform() { av_tx_uninit(&context); }
  bool init(bool inverse) {
    const float scale = inverse ? 1.0f / size : 1.0f;
    return av_tx_init(&context, &run, AV_TX_FLOAT_RDFT, inverse, size, &scale,
                      AV_TX_UNALIGNED) >= 0;
  }
};

float power(AVComplexFloat z) { return z.re * z.re + z.im * z.im; }
}  // namespace

// A severely masked voice can make the decoder fill its whole context with
// one phrase. Ignore punctuation changes, but allow ordinary short repeats.
bool hasLoop(const QString& text) {
  if (text.size() < 20) return false;
  QString letters;
  for (QChar c : text)
    if (c.isLetterOrNumber()) letters += c.toLower();
  const int count = int(letters.size());
  for (int period = 1; period <= std::min(32, count / 6); ++period) {
    int matched = 0;
    for (int i = period; i < count; ++i) {
      matched = letters.at(i) == letters.at(i - period) ? matched + 1 : 0;
      if (matched + period >= std::max(20, period * 6)) return true;
    }
  }
  return false;
}

bool enhance(const std::vector<float>& input, std::vector<float>& output,
             const std::atomic_bool& cancel) {
  const int count = int(input.size());
  output.assign(count, 0);
  if (cancel || !count) return !cancel;
  Transform forward, inverse;
  if (!forward.init(false) || !inverse.init(true)) return false;
  // A sine window on analysis and synthesis sums to unity with 50% overlap.
  // Include partial frames at both ends so no delay or padding reaches SRT.
  std::array<float, size> window, samples;
  for (int j = 0; j < size; ++j)
    window[j] = std::sin(3.14159265f * (j + 0.5f) / size);
  const int frames = (count + hop - 1) / hop + 1;
  std::vector<Spectrum> spectra(frames);
  for (int i = 0; i < frames; ++i) {
    if (cancel) return false;
    const int offset = (i - 1) * hop;
    for (int j = 0; j < size; ++j) {
      const int pos = offset + j;
      samples[j] = pos >= 0 && pos < count ? input[pos] * window[j] : 0;
    }
    forward.run(forward.context, spectra[i].data(), samples.data(), sizeof(float));
  }
  // Every 512 ms estimate a floor per frequency from the quietest quarter
  // of nearby frames. A soft mask preserves quieter consonants and avoids
  // cutting out entire bands when music and speech overlap.
  for (int first = 0; first < frames; first += block) {
    if (cancel) return false;
    const int begin = std::max(0, first - block);
    const int end = std::min(frames, first + 2 * block);
    std::array<float, bins> floor;
    std::array<float, 3 * block> powers;
    for (int b = 0; b < bins; ++b) {
      for (int i = begin; i < end; ++i) powers[i - begin] = power(spectra[i][b]);
      const auto low = powers.begin() + (end - begin) / 4;
      std::nth_element(powers.begin(), low, powers.begin() + (end - begin));
      floor[b] = *low;
    }
    for (int i = first; i < std::min(first + block, frames); ++i) {
      auto masked = spectra[i];  // The inverse FFT destroys its input.
      for (int b = 0; b < bins; ++b) {
        const float p = power(masked[b]);
        float gain = 0.13f + 0.87f * p / (p + 3.0f * floor[b] + 1e-16f);
        if (b < 5) gain *= b < 3 ? 0.2f : 0.65f;
        masked[b].re *= gain;
        masked[b].im *= gain;
      }
      inverse.run(inverse.context, samples.data(), masked.data(), sizeof(AVComplexFloat));
      const int offset = (i - 1) * hop;
      for (int j = std::max(0, -offset); j < std::min(size, count - offset); ++j)
        output[offset + j] += samples[j] * window[j];
    }
  }
  return !cancel;
}
}  // namespace SpeechFocus
