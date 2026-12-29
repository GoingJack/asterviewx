#pragma once

#include <QString>

namespace Format {
// Match hour digits on both sides of a playback timeline.
QString time(qint64 milliseconds, qint64 durationMs = 0);
QString duration(qint64 milliseconds);
QString fileSize(qint64 bytes);
}  // namespace Format
