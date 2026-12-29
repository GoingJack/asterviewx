#pragma once

#include "IndexMemory.h"
#include "Scanner.h"

#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace FileSearch {

enum class Kind : uint8_t { All, Folder, Video, Image, Audio, Document, Archive, Other };

struct Counts {
  uint64_t files = 0, folders = 0, missing = 0;
  uint64_t total() const { return files + folders; }
};

struct Query;
struct Result;
enum class PathPart { Full, Parent, Name };
struct Item {
  std::string path;
  Kind kind = Kind::All;
  uint32_t parent = 0;
};

// One tree per root. Each row stores a basename once. Parent and sibling links
// are 32-bit row numbers, independent of a filesystem's native ID format.
// Writers append in batches, readers never access partially published records.
class Index {
 public:
  explicit Index(std::string root, bool trackStats = false);
  void append(const Batch& batch);
  void reset();
  Counts finish();
  Counts counts() const;
  uint32_t generation() const;
  uint64_t statsRevision() const;
  bool tracksStats() const { return trackStats_; }
  const std::string& root() const { return root_; }
  Item item(uint32_t row, uint32_t generation, PathPart part = PathPart::Full) const;

  // Refresh the immediate children of this directory. Newly arrived
  // subdirectories are followed, existing subtrees keep their IDs.
  bool refresh(const std::string& directory, const std::atomic_bool& cancel,
               bool recursive = false, std::vector<std::string>* retry = nullptr,
               const Names* only = nullptr);
  void search(const Query& query, Result& result, const std::atomic_bool& cancel) const;

 private:
  friend class Cache;
  friend struct SortCache;
  using Id = uint32_t;
  struct Entry {
    Id parent = 0, first = 0, next = 0;
    uint32_t offset = 0, mask = 0;
    uint16_t length = 0;
    Kind kind = Kind::All;  // reserved for a missing parent or tombstone
    uint8_t flags = 0;
  };
  enum Flag { Unicode = 1, Boundary = 2 };
#ifdef _WIN32
  // A read-only mapping with explicit copies of 48 KiB row blocks avoids
  // reserving page-file commit for a writable copy of the complete file.
  static constexpr Id blockSize = 2048;
#else
  static constexpr Id blockSize = 16384;
#endif
  static constexpr Id patchLimit = 65536;
  struct Block {
    IndexBuffer<Entry> entries;
    IndexBuffer<char> names;
    // Row and text storage can detach independently. Names stay mapped even
    // when sibling links on the corresponding row block change.
    Entry* mapped = nullptr;
    const char* mappedText = nullptr;
    // Separate from the mapped name index. Only allocate for a monitored
    // drive when real directory metadata has been observed in this block.
    std::unique_ptr<FileStats[]> stats;
    const FileStats* mappedStats = nullptr;
    uint32_t textBytes = 0;
    explicit Block(bool allocate = true);
    Entry* rows() { return mapped ? mapped : entries.data(); }
    const Entry* rows() const { return mapped ? mapped : entries.data(); }
    const char* text() const { return mappedText ? mappedText : names.data(); }
    const FileStats* fileStats() const { return stats ? stats.get() : mappedStats; }
    size_t bytes() const { return mappedText ? textBytes : names.size(); }
    void detachRows(Id used);
    void grow(Id used);
  };
  Entry& edit(Id i);
  const Entry& at(Id i) const { return blocks_[i / blockSize].rows()[i % blockSize]; }
  std::string_view name(Id i) const;
  std::string absolute(Id i) const;
  Id allocate();
  Id directory(uint64_t key);
  void insert(Id i, Id parent, const Record& record);
  void setStats(Id id, const FileStats& stats);
  void removeTree(Id i);

  const std::string root_;
  const bool trackStats_;
  mutable std::mutex mutex_;
  uint64_t statsRevision_ = 0;
  Counts counts_;
  Id size_ = 0;
  uint32_t generation_ = 0;
  bool building_ = true;
  std::shared_ptr<void> mapping_, statsMapping_;
  Id baseSize_ = 0;
  std::unordered_set<Id> modified_;
  std::vector<Block> blocks_;
  std::unordered_map<uint64_t, Id> dirs_;
};

uint32_t nameMask(std::string_view name);
}  // namespace FileSearch
