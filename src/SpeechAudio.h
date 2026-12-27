#pragma once

#include <QString>
#include <QVector>

#include <atomic>
#include <functional>

namespace SpeechAudio {

constexpr int kSampleRate = 16000;

struct Track {
  int index;  // Absolute container stream index, including non-audio streams.
  QString title;
  QString language;
  int channels;
};

// Returns decodable audio streams in container order, or none on failure
// or cancellation. Probing can involve disk I/O and belongs on a worker.
QVector<Track> tracks(const QString& path, const std::atomic_bool& cancel);

// The mono float samples are valid during the call only. Times are relative
// to the media timeline. Duration is zero when unavailable.
using Consumer = std::function<bool(const float* samples, int count, qint64 startMs,
                                    qint64 durationMs)>;

// A streamIndex of -1 selects the best audio stream. Explicit selections
// never fall back to another stream. Returns a message on failure, or an
// empty string on success, cancellation or a consumer returning false.
QString decode(const QString& path, const std::atomic_bool& cancel, const Consumer& consume,
               int streamIndex = -1);

}  // namespace SpeechAudio
