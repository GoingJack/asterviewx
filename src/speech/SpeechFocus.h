#pragma once

#include <QString>

#include <atomic>
#include <vector>

namespace SpeechFocus {
// Reduce persistent background energy in one 16 kHz mono inference window.
// Never modify the raw samples retained for the next window.
bool enhance(const std::vector<float>& input, std::vector<float>& output,
             const std::atomic_bool& cancel);
bool hasLoop(const QString& text);
}  // namespace SpeechFocus
