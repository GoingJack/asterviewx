#pragma once

#include "Scanner.h"

#include <array>
#include <memory>

namespace FileSearch {
// Report directories that need reconciliation, never assume every individual
// event was delivered. An empty path signals loss of coverage.
class Monitor {
 public:
  virtual ~Monitor() = default;
};
// Recheck the entire subtree for coalesced events and directory replacements.
enum class Change { Entry, Children, Subtree };
using Changed = std::function<void(std::string, Change)>;
std::unique_ptr<Monitor> monitor(const Root& root, Changed changed);

using JournalId = std::array<uint8_t, 16>;
struct ChangePoint {
  std::string identity;  // volume, directory and access context, independent of its path
  JournalId journal{};
  uint64_t position = 0;
  uint64_t first = 0;
  bool readOnly = false;
  bool available() const { return journal != JournalId{}; }
  bool covers(const ChangePoint& old) const {
    return !identity.empty() && identity == old.identity &&
           ((readOnly && old.readOnly) ||
            (available() && old.journal == journal && old.position >= first &&
             old.position <= position));
  }
};

ChangePoint changePoint(const Root& root);
// Called on the scan worker. A false return means the history cannot certify
// the interval. The caller must verify the tree before advancing its cursor.
bool replayChanges(const Root& root, const ChangePoint& old, const ChangePoint& now,
                   const std::atomic_bool& cancel, const Changed& changed);
}  // namespace FileSearch
