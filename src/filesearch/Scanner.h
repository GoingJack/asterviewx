#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace FileSearch {

#ifdef __APPLE__
inline constexpr char dataVolume[] = "/System/Volumes/Data";
#endif

// Paths use UTF-8 and forward slashes. Volume enumeration is only valid at
// a mount root. A folder request must never accidentally enumerate its volume.
enum class Method { Automatic, Volume, Directory };
struct Root {
  std::string path;
  bool volume = false;
};

// A directory walk can supply both of these without opening a file. A
// name-only backend (e.g. NTFS volume enumeration) leaves them unread.
struct FileStats {
  static constexpr int64_t unread = INT64_MAX, unknown = INT64_MIN;
  int64_t modified = unread, bytes = unread;
};

struct Record {
  uint64_t parent = 0;     // zero refers to this scan's root
  uint64_t directory = 0;  // zero for non-directories
  std::string name;
  bool descend = true;     // false at mount points and reparse points
#ifdef _WIN32
  FileStats stats;
#endif
};

using Batch = std::vector<Record>;
using Receiver = std::function<void(const Batch&)>;
struct ScanReport {
  Method method = Method::Directory;
  uint64_t skipped = 0;
  int error = 0;  // nonzero means the scan was incomplete
};

std::vector<Root> localRoots();
unsigned workerCount();

// Both fresh enumeration and a history-gap verification walk top-down.
// The visitor assigns IDs before publishing child directories to other workers.
struct Directory {
  std::string path;
  uint64_t id;
};
using Visitor = std::function<void(unsigned worker, Directory& current,
                                   std::vector<Directory>& children)>;
void visitDirectories(Directory root, unsigned workers, const std::atomic_bool& cancel,
                      const Visitor& visit);

// A receiver may run on multiple directory workers. Partial volume data must
// be discarded before falling back to a walk.
ScanReport scan(const Root& root, Method method, unsigned workers,
                const std::atomic_bool& cancel, const Receiver& receive,
                const std::function<void()>& reset);

// Platform primitives. listDirectory returns one directory's immediate children
// only. Outgoing directory IDs are assigned by the parallel walker.
int listDirectory(const std::string& path, Batch& entries, const std::atomic_bool& cancel);
using Names = std::set<std::string, std::less<>>;
// Probe exact file-event targets. Fall back to a full directory read when
// names are ambiguous or the filesystem cannot supply the requested metadata.
bool lookupNames(const std::string& path, const Names& names, Batch& entries,
                 const std::atomic_bool& cancel);
ScanReport scanVolume(const std::string& root, const std::atomic_bool& cancel,
                      const Receiver& receive);
}  // namespace FileSearch
