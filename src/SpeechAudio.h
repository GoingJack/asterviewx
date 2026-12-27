#pragma once

#include <QString>

#include <atomic>
#include <functional>

namespace SpeechAudio {

constexpr int kSampleRate = 16000;
// The mono float samples are valid during the call only. Times are relative
// to the media timeline. Duration is zero when unavailable.
using Consumer = std::function<bool(const float* samples, int count, qint64 startMs,
                                    qint64 durationMs)>;

// Returns a message on failure. Cancellation and a consumer returning false
// both stop decoding immediately without reporting an error.
QString decode(const QString& path, const std::atomic_bool& cancel, const Consumer& consume);

}  // namespace SpeechAudio
