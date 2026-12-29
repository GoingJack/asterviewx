#pragma once

#include "ClipboardHistory.h"

namespace ClipboardStore {
constexpr int maxCharacters = 1024 * 1024;
constexpr int maxFiles = 1024;
constexpr int maxTotalCharacters = 8 * maxCharacters;

// Evict only older, unpinned entries. A new item that cannot fit alongside
// pins is rejected without disturbing the previous snapshot.
void trim(QVector<ClipboardEntry>& entries, const ClipboardOptions& options);
bool load(const QString& directory, const ClipboardOptions& options,
          QVector<ClipboardEntry>& entries);
bool save(const QString& directory, const QVector<ClipboardEntry>& entries);
}  // namespace ClipboardStore
