#pragma once

#include "Scanner.h"

#include <map>

namespace FileSearch::Win {
std::wstring extendedPath(const std::string& path);
std::string utf8(const wchar_t* data, int chars);

inline int64_t millis(uint32_t high, uint32_t low) {
  const auto ticks = uint64_t(high) << 32 | low;
  return ticks ? int64_t(ticks / 10000) - 11644473600000LL : FileStats::unknown;
}

// One response to FSCTL_ENUM_USN_DATA, including its leading resume cursor.
// A bad or unsupported record invalidates the entire page.
bool decodePage(const unsigned char* bytes, size_t size, uint64_t rootId,
                uint64_t& cursor, Batch& records);
// USN history needs only parent references, including both sides of a move.
bool decodeChanges(const unsigned char* bytes, size_t size, uint64_t& cursor,
                   std::map<uint64_t, bool>& directories);
}  // namespace FileSearch::Win
