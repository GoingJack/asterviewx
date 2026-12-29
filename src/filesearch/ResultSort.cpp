#include "ResultSort.h"

#include <QCoreApplication>
#include <QDir>

#ifdef Q_OS_WIN
#include "Scanner_win.h"
#include <qt_windows.h>
#else
#include <sys/stat.h>
#endif

#include <algorithm>
#include <cstring>
#include <numeric>
#include <system_error>
#include <thread>

namespace FileSearch {
qint64 Details::value(Column column) const {
  switch (column) {
    case Column::Size: return bytes;
    case Column::Modified: return modified;
    case Column::Created: return created;
    case Column::Accessed: return accessed;
    case Column::Attributes: {
      // Up to eight ASCII flags, zero-padded on the right, have the same
      // order as the displayed strings and fit in a single numeric key.
      qint64 key = 0;
      for (int i = 0; i < 8; ++i)
        key = (key << 8) | (i < attributes.size() ? attributes[i].unicode() : 0);
      return key;
    }
    default: return unknown;
  }
}

#ifdef Q_OS_WIN
namespace {
template <typename Data>
Details windowsDetails(const Data& data) {
  Details info;
  const auto millis = [](FILETIME time) {
    return Win::millis(time.dwHighDateTime, time.dwLowDateTime);
  };
  info.modified = millis(data.ftLastWriteTime);
  info.created = millis(data.ftCreationTime);
  info.accessed = millis(data.ftLastAccessTime);
  const auto flags = data.dwFileAttributes;
  if (!(flags & FILE_ATTRIBUTE_DIRECTORY))
    info.bytes = qint64(quint64(data.nFileSizeHigh) << 32 | data.nFileSizeLow);
  if (flags & FILE_ATTRIBUTE_READONLY) info.attributes += 'R';
  if (flags & FILE_ATTRIBUTE_HIDDEN) info.attributes += 'H';
  if (flags & FILE_ATTRIBUTE_SYSTEM) info.attributes += 'S';
  if (flags & FILE_ATTRIBUTE_DIRECTORY) info.attributes += 'D';
  if (flags & FILE_ATTRIBUTE_ARCHIVE) info.attributes += 'A';
  if (flags & FILE_ATTRIBUTE_REPARSE_POINT) info.attributes += 'L';
  if (flags & FILE_ATTRIBUTE_COMPRESSED) info.attributes += 'C';
  if (flags & FILE_ATTRIBUTE_ENCRYPTED) info.attributes += 'E';
  return info;
}
}  // namespace
#endif

Details readDetails(const std::string& path) {
  if (path.empty()) return {};
#ifdef Q_OS_WIN
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(Win::extendedPath(path).c_str(), GetFileExInfoStandard, &data))
    return {};
  return windowsDetails(data);
#else
  Details info;
  struct stat data{};
  if (lstat(path.c_str(), &data)) return info;
  const auto millis = [](timespec time) {
    return qint64(time.tv_sec) * 1000 + time.tv_nsec / 1000000;
  };
  info.modified = millis(data.st_mtimespec);
  info.created = millis(data.st_birthtimespec);
  info.accessed = millis(data.st_atimespec);
  if (!S_ISDIR(data.st_mode)) info.bytes = data.st_size;
  if (!(data.st_mode & S_IWUSR)) info.attributes += 'R';
  if ((data.st_flags & UF_HIDDEN) || path[path.rfind('/') + 1] == '.') info.attributes += 'H';
  if (S_ISDIR(data.st_mode)) info.attributes += 'D';
  if (S_ISLNK(data.st_mode)) info.attributes += 'L';
  return info;
#endif
}

QString typeName(Kind kind) {
  switch (kind) {
    case Kind::Folder: return QCoreApplication::translate("FileSearchDialog", "Folder");
    case Kind::Video: return QCoreApplication::translate("FileSearchDialog", "Video");
    case Kind::Image: return QCoreApplication::translate("FileSearchDialog", "Image");
    case Kind::Audio: return QCoreApplication::translate("FileSearchDialog", "Audio");
    case Kind::Document: return QCoreApplication::translate("FileSearchDialog", "Document");
    case Kind::Archive: return QCoreApplication::translate("FileSearchDialog", "Archive");
    default: return QCoreApplication::translate("FileSearchDialog", "File");
  }
}

// For folders without per-file metadata tracking, before reusing a column
// on a direction change, require a clean notification handle covering the
// entire read. No polling thread, and no assumptions on unsupported roots.
struct SortCache::Watch {
#ifdef Q_OS_WIN
  Watch(const std::string& root, Column column) {
    if (root.compare(0, 2, "//") == 0) return;
    DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME;
    if (column == Column::Modified) filter |= FILE_NOTIFY_CHANGE_LAST_WRITE;
    else if (column == Column::Size) filter |= FILE_NOTIFY_CHANGE_SIZE;
    else if (column == Column::Attributes) filter |= FILE_NOTIFY_CHANGE_ATTRIBUTES;
    else return;
    handle = FindFirstChangeNotificationW(Win::extendedPath(root).c_str(), TRUE, filter);
  }
  ~Watch() { if (handle != INVALID_HANDLE_VALUE) FindCloseChangeNotification(handle); }
  bool unchanged() const {
    return handle != INVALID_HANDLE_VALUE && WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
  }
  HANDLE handle = INVALID_HANDLE_VALUE;
#else
  Watch(const std::string&, Column) {}
  bool unchanged() const { return false; }
#endif
};

// Read contiguous ranges directly from the per-drive blocks. A whole-disk
// result can have thousands of small gaps after live updates. Walking the
// runs avoids a binary search and a mutex acquisition for every row.
size_t SortCache::indexedKeys(const Result::Group& group, Column column, qint64* values,
                              const std::atomic_bool& cancel) {
  const auto& table = *group.catalog;
  const auto field = column == Column::Size ? &FileStats::bytes : &FileStats::modified;
  constexpr size_t block = Index::blockSize;
  size_t copied = 0, run = 0;
  for (size_t row = 0; row < group.size();) {
    if (cancel) return copied;
    std::lock_guard<std::mutex> lock(table.mutex_);
    if (table.generation_ != group.generation) return copied;
    const size_t end = std::min(row + block, group.size());
    if (group.runs.empty()) {
      for (; row < end; ++row) {
        const auto id = group.rows[row];
        const auto* data = table.blocks_[id / block].fileStats();
        if (!data) continue;
        values[row] = data[id % block].*field;
        copied += values[row] != FileStats::unread;
      }
      continue;
    }
    while (row < end) {
      const auto& range = group.runs[run];
      const auto id = range.first + row - range.offset;
      const auto limit = run + 1 < group.runs.size() ? group.runs[run + 1].offset : group.length;
      const auto n = std::min({end - row, limit - row, block - id % block});
      const auto* data = table.blocks_[id / block].fileStats();
      if (data) {
        const auto* source = data + id % block;
        for (size_t i = 0; i < n; ++i) {
          values[row + i] = source[i].*field;
          copied += values[row + i] != FileStats::unread;
        }
      }
      row += n;
      if (row == limit) ++run;
    }
  }
  return copied;
}

namespace {
constexpr auto unread = FileStats::unread;

#ifdef Q_OS_WIN
// Filtered results also tend to visit siblings consecutively. Only retain
// names requested in this batch, never all entries of a large directory.
class DirectoryDetails {
 public:
  void read(const Result::Group& group, size_t begin, size_t end, Column column,
            qint64* keys, const std::atomic_bool& cancel) {
    for (size_t row = begin; row < end && !cancel; ++row) {
      if (keys[row] != unread) continue;
      const auto id = group.idAt(row);
      auto item = group.catalog->item(id, group.generation, PathPart::Name);
      if (item.path.empty() || (column == Column::Size && item.kind == Kind::Folder)) {
        keys[row] = Details::unknown;
        continue;
      }
      if (!pending_.empty() && item.parent != parent_) flush(column, cancel);
      if (pending_.empty()) {
        parent_ = item.parent;
        prefix_ = group.catalog->item(id, group.generation, PathPart::Parent).path;
        if (prefix_.empty()) {
          keys[row] = Details::unknown;
          continue;
        }
        if (prefix_.back() != '/') prefix_ += '/';
      }
      const auto added = pending_.emplace(std::move(item.path), keys + row);
      if (!added.second) keys[row] = readDetails(prefix_ + added.first->first).value(column);
    }
    flush(column, cancel);
  }

 private:
  void flush(Column column, const std::atomic_bool& cancel) {
    if (pending_.size() >= 3 && !cancel) {
      // A handful of matches in a huge directory should still be cheap.
      size_t budget = pending_.size() * 8;
      WIN32_FIND_DATAW data{};
      const auto pattern = Win::extendedPath(prefix_ + "*");
      HANDLE handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                       FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
      if (handle != INVALID_HANDLE_VALUE) {
        do {
          if (cancel) break;
          const auto name = Win::utf8(data.cFileName, int(wcslen(data.cFileName)));
          const auto it = pending_.find(name);
          if (it != pending_.end()) {
            *it->second = windowsDetails(data).value(column);
            pending_.erase(it);
          }
        } while (!pending_.empty() && --budget && FindNextFileW(handle, &data));
        FindClose(handle);
      }
    }
    // Sparse hits, missing names and enumeration failures all have the
    // same direct fallback, including case-insensitive lookups.
    for (const auto& [name, key] : pending_) {
      if (cancel) break;
      *key = readDetails(prefix_ + name).value(column);
    }
    pending_.clear();
  }

  uint32_t parent_ = 0;
  std::string prefix_;
  std::unordered_map<std::string, qint64*> pending_;
};
#endif

// Fold once per name, not per comparison. Store the key bytes together so a
// large disk search doesn't allocate a QString for every single result.
struct TextKeys {
  IndexBuffer<char> bytes;
  size_t last = 0;

  qint64 add(const QString& value) {
    const auto key = value.normalized(QString::NormalizationForm_C).toCaseFolded().toUtf8();
    if (bytes.empty() || std::strcmp(bytes.data() + last, key.constData())) {
      last = bytes.size();
      bytes.insert(bytes.end(), key.constData(), key.constData() + key.size() + 1);
    }
    return qint64(last);
  }

  // Compare digit runs by magnitude without converting arbitrarily long file
  // numbers to integers. E.g. clip2 precedes clip10.
  int compare(qint64 left, qint64 right) const {
    if (left == right) return 0;
    const auto digit = [](char ch) { return ch >= '0' && ch <= '9'; };
    const char* a = bytes.data() + left;
    const char* b = bytes.data() + right;
    while (*a && *b) {
      if (digit(*a) && digit(*b)) {
        while (*a == '0') ++a;
        while (*b == '0') ++b;
        const auto* x = a;
        const auto* y = b;
        while (digit(*a)) ++a;
        while (digit(*b)) ++b;
        if (a - x != b - y) return a - x < b - y ? -1 : 1;
        if (const int cmp = std::memcmp(x, y, size_t(a - x))) return cmp;
      } else if (*a == *b) {
        ++a;
        ++b;
      } else break;
    }
    return int(static_cast<unsigned char>(*a)) - int(static_cast<unsigned char>(*b));
  }
};

// Keep the caller busy too. A thread quota must not leave holes in a
// partitioned pass: process any unstarted ranges on the calling thread.
template <typename Job>
void parallel(size_t workers, const Job& job) {
  std::vector<std::thread> pool;
  pool.reserve(workers - 1);
  for (size_t i = 1; i < workers; ++i) {
    try {
      pool.emplace_back(job, i);
    } catch (const std::system_error&) {
      break;
    }
  }
  job(0);
  for (size_t i = pool.size() + 1; i < workers; ++i) job(i);
  for (auto& thread : pool) thread.join();
}

// Stable byte-wise radix sort. Each worker owns a contiguous slice, and
// within a bucket the slices are written in their original order. Equal
// dates and sizes therefore retain relevance order even when descending.
IndexBuffer<uint32_t> numericOrder(const IndexBuffer<qint64>& keys, Qt::SortOrder direction,
                                   const std::atomic_bool& cancel) {
  const auto n = keys.size();
  const auto workers = std::min<size_t>(workerCount(), (n + 262143) / 262144);
  IndexBuffer<uint32_t> rows(n), scratch(n);
  IndexBuffer<uint8_t> digits(n);
  std::vector<std::array<uint32_t, 256>> offsets(workers);
  // Normalize to the observed range. An unknown size (e.g. a directory)
  // must sort last without forcing eight passes for a small numeric range.
  std::vector<qint64> low(workers, INT64_MAX), high(workers, INT64_MIN);
  parallel(workers, [&](size_t w) {
    qint64 lo = INT64_MAX, hi = INT64_MIN;
    const size_t end = n * (w + 1) / workers;
    for (size_t i = n * w / workers; i < end; ++i) {
      if (!(i % 4096) && cancel) return;
      rows[i] = uint32_t(i);
      if (keys[i] == Details::unknown) continue;
      lo = std::min(lo, keys[i]);
      hi = std::max(hi, keys[i]);
    }
    low[w] = lo;
    high[w] = hi;
  });
  if (cancel) return {};
  const auto lo = *std::min_element(low.begin(), low.end());
  const auto hi = *std::max_element(high.begin(), high.end());
  if (hi == Details::unknown) return rows;
  // Unsigned subtraction also handles negative and pre-1970 dates safely.
  const auto unknown = uint64_t(hi) - uint64_t(lo) + 1;
  const auto key = [=](qint64 value) {
    if (value == Details::unknown) return unknown;
    return direction == Qt::AscendingOrder ? uint64_t(value) - uint64_t(lo)
                                          : uint64_t(hi) - uint64_t(value);
  };
  for (unsigned shift = 0; shift < 64 && (unknown >> shift) && !cancel; shift += 8) {
    parallel(workers, [&](size_t w) {
      auto& counts = offsets[w];
      counts.fill(0);
      const size_t end = n * (w + 1) / workers;
      for (size_t i = n * w / workers; i < end; ++i) {
        if (!(i % 4096) && cancel) return;
        const auto digit = uint8_t(key(keys[rows[i]]) >> shift);
        digits[i] = digit;
        ++counts[digit];
      }
    });
    if (cancel) return {};
    uint32_t next = 0;
    size_t buckets = 0;
    for (size_t digit = 0; digit < 256; ++digit) {
      const auto start = next;
      for (auto& part : offsets) {
        const auto count = part[digit];
        part[digit] = next;
        next += count;
      }
      buckets += next != start;
    }
    if (buckets <= 1) continue;
    parallel(workers, [&](size_t w) {
      auto& positions = offsets[w];
      const auto end = n * (w + 1) / workers;
      for (size_t i = n * w / workers; i < end; ++i) {
        if (!(i % 4096) && cancel) return;
        scratch[positions[digits[i]]++] = rows[i];
      }
    });
    rows.swap(scratch);
  }
  if (cancel) return {};
  return rows;
}

IndexBuffer<size_t> permutation(const IndexBuffer<qint64>& keys, const TextKeys& text,
                                Qt::SortOrder direction, const std::atomic_bool& cancel) {
  IndexBuffer<size_t> order(keys.size());
  std::iota(order.begin(), order.end(), size_t(0));
  // Don't change the comparison relation part way through a sort. Unwind
  // promptly when a new query or a different header supersedes this one.
  struct Cancelled {};
  size_t checks = 0;
  try {
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      if (!(++checks % 4096) && cancel) throw Cancelled{};
      const auto x = keys[a], y = keys[b];
      if (x == y) return a < b;
      if (x == Details::unknown || y == Details::unknown) return y == Details::unknown;
      const int cmp = text.bytes.empty() ? (x < y ? -1 : 1) : text.compare(x, y);
      if (!cmp) return a < b;
      return direction == Qt::AscendingOrder ? cmp < 0 : cmp > 0;
    });
  } catch (const Cancelled&) {
    return {};
  }
  return order;
}

// Most matches share a directory with many others. Sort each parent path
// once, then scatter its children in the original relevance order.
IndexBuffer<size_t> byLocation(const Result& result, Qt::SortOrder direction,
                               const std::atomic_bool& cancel) {
  std::unordered_map<const Index*, std::unordered_map<uint32_t, size_t>> parents;
  IndexBuffer<qint64> paths;
  IndexBuffer<size_t> directory, counts;
  directory.reserve(result.count);
  TextKeys text;
  for (size_t i = 0; i < result.count; ++i) {
    if (cancel) return {};
    const auto key = result.key(i);
    const auto item = key.catalog->item(key.id, key.generation, PathPart::Name);
    auto& folders = parents[key.catalog];
    const auto entry = folders.try_emplace(item.parent, paths.size());
    if (entry.second) {
      const auto parent = key.catalog->item(key.id, key.generation, PathPart::Parent);
      paths.push_back(text.add(QDir::toNativeSeparators(displayPath(parent.path))));
      counts.push_back(0);
    }
    directory.push_back(entry.first->second);
    ++counts[directory.back()];
  }
  const auto sorted = permutation(paths, text, direction, cancel);
  if (cancel) return {};
  size_t next = 0;
  for (const auto id : sorted) {
    const auto count = counts[id];
    counts[id] = next;
    next += count;
  }
  IndexBuffer<size_t> order(result.count);
  for (size_t i = 0; i < result.count; ++i) order[counts[directory[i]]++] = i;
  return order;
}

// Both match lists are ordered by ID within a rank and catalog. A live
// rename removes an ID and appends a new one. Merge instead of allocating
// a hash table or a drive-sized array for e.g. "*.cpp".
size_t reuseKeys(const Result::Group& group, const Result::Group& previous,
                 const qint64* saved, qint64* keys, const std::atomic_bool& cancel) {
  size_t copied = 0;
  for (size_t i = 0, j = 0; i < group.size() && j < previous.size() && !cancel;) {
    const auto now = group.idAt(i), old = previous.idAt(j);
    if (now == old && keys[i] == unread) {
      keys[i] = saved[j];
      ++copied;
    }
    if (now <= old) ++i;
    if (old <= now) ++j;
  }
  return copied;
}

// Reserve disjoint ranges on the query worker. No filesystem calls under
// the index lock, and never more readers than a normal directory scan.
void readKeys(const Result::Group& group, Column column, qint64* keys, size_t missing,
              const std::atomic_bool& cancel) {
  constexpr size_t batch = 512;
  std::vector<size_t> ranges{0};
  for (size_t end = batch; end < group.size(); end += batch) {
    if (cancel) return;
#ifdef Q_OS_WIN
    // A directory enumeration always starts at its first entry. Don't
    // restart every 512 names in a large folder. Cap per-reader scratch
    // space even when the whole result belongs to a single directory.
    const auto parent = [&](size_t row) {
      return group.catalog->item(group.idAt(row), group.generation, PathPart::Name).parent;
    };
    if (missing > batch && end - ranges.back() < 32768 &&
        parent(end - 1) == parent(std::min(end + batch, group.size()) - 1)) continue;
#endif
    ranges.push_back(end);
  }
  const auto workers = std::min({size_t(workerCount()), ranges.size(), (missing + batch - 1) / batch});
  ranges.push_back(group.size());
  std::atomic<size_t> next{0};
  parallel(workers, [&](size_t) {
#ifdef Q_OS_WIN
    DirectoryDetails folder;
#endif
    while (!cancel) {
      const auto i = next.fetch_add(1, std::memory_order_relaxed);
      if (i + 1 >= ranges.size()) break;
      const auto begin = ranges[i], end = ranges[i + 1];
#ifdef Q_OS_WIN
      folder.read(group, begin, end, column, keys, cancel);
#else
      for (size_t row = begin; row < end && !cancel; ++row) {
        if (keys[row] != unread) continue;
        const auto item = group.catalog->item(group.idAt(row), group.generation);
        keys[row] = column == Column::Size && item.kind == Kind::Folder
            ? Details::unknown : readDetails(item.path).value(column);
      }
#endif
    }
  });
}

SortCache metadataKeys(const Result& result, Sort sort, const std::atomic_bool& cancel,
                       const SortCache* cache, bool& allIndexed) {
  SortCache next;
  next.sort = sort;
  next.values.resize(result.count, unread);
  size_t offset = 0, saved = 0, index = 0;
  for (const auto& rank : result.ranks) {
    for (const auto& group : rank) {
      if (cancel) return {};
      auto* values = next.values.data() + offset;
      size_t missing = group.size();
      const bool indexed = group.catalog->tracksStats() &&
          (sort.column == Column::Modified || sort.column == Column::Size);
      if (indexed) missing -= SortCache::indexedKeys(group, sort.column, values, cancel);
      if (missing) allIndexed = false;
      std::shared_ptr<SortCache::Watch> watch;
      if (cache && index < cache->catalogs.size()) {
        const auto& previous = cache->catalogs[index];
        const auto& old = previous.matches;
        if (missing && old.catalog == group.catalog && old.generation == group.generation &&
            (indexed || sort.order == cache->sort.order ||
             (previous.watch && previous.watch->unchanged()))) {
          missing -= reuseKeys(group, old, cache->values.data() + saved, values, cancel);
          watch = previous.watch;
        }
        saved += old.size();
      }
      if (cache) {
        if (!indexed && group.size() && !watch)
          watch = std::make_shared<SortCache::Watch>(group.catalog->root(), sort.column);
        next.catalogs.push_back({group, std::move(watch)});
      }
      if (missing && !cancel) readKeys(group, sort.column, values, missing, cancel);
      offset += group.size();
      ++index;
    }
  }
  return next;
}

// Reverse the distinct keys, keeping ties in relevance order and missing
// values at the end in both directions.
template <typename Offset>
IndexBuffer<Offset> reverseGroups(const IndexBuffer<Offset>& previous,
                                 const IndexBuffer<qint64>& keys,
                                 const std::atomic_bool& cancel) {
  IndexBuffer<Offset> order;
  order.reserve(previous.size());
  size_t known = previous.size();
  while (known && keys[previous[known - 1]] == Details::unknown && !cancel) --known;
  for (size_t end = known; end;) {
    const auto key = keys[previous[end - 1]];
    size_t first = end - 1;
    while (first && keys[previous[first - 1]] == key && !cancel) --first;
    if (cancel) return {};
    order.insert(order.end(), previous.begin() + first, previous.begin() + end);
    end = first;
  }
  order.insert(order.end(), previous.begin() + known, previous.end());
  return order;
}
}  // namespace

void sortResults(Result& result, Sort sort, const std::atomic_bool& cancel,
                 SortCache* cache, const Result* previous) {
  result.order.clear();
  result.compactOrder.clear();
  const auto col = sort.column;
  // Small results are cheap to probe directly. Retain at most one column.
  if (cache && (cache->sort.column != col || result.count < 512)) *cache = {};
  if (result.count < 512) cache = nullptr;
  if (col == Column::Relevance || result.count < 2 || cancel) return;
  if (col == Column::Location) {
    result.order = byLocation(result, sort.order, cancel);
    return;
  }
  if (col != Column::Name && col != Column::Extension && col != Column::Type) {
    bool allIndexed = true;
    auto keys = metadataKeys(result, sort, cancel, cache, allIndexed);
    if (cancel) return;
    const bool flip = previous && cache && sort.order != cache->sort.order &&
                      keys.values == cache->values;
    if (flip && previous->compactOrder.size() == result.count)
      result.compactOrder = reverseGroups(previous->compactOrder, keys.values, cancel);
    else if (flip && previous->order.size() == result.count)
      result.order = reverseGroups(previous->order, keys.values, cancel);
    else if (result.count >= 65536 && result.count <= UINT32_MAX)
      result.compactOrder = numericOrder(keys.values, sort.order, cancel);
    else
      result.order = permutation(keys.values, {}, sort.order, cancel);
    // The drive blocks already retain both columns. Don't pin a second
    // 8-byte value and a duplicate match ID for each of millions of rows.
    if (cache && !cancel) *cache = allIndexed ? SortCache{} : std::move(keys);
    return;
  }
  IndexBuffer<qint64> keys;
  keys.reserve(result.count);
  TextKeys text;
  std::array<qint64, size_t(Kind::Other) + 1> types{};
  if (col == Column::Type)
    for (size_t i = 0; i < types.size(); ++i) types[i] = text.add(typeName(Kind(i)));
  for (size_t i = 0; i < result.count; ++i) {
    if (cancel) return;
    const auto item = result.item(i, PathPart::Name);
    if (item.path.empty()) keys.push_back(Details::unknown);
    else if (col == Column::Name) keys.push_back(text.add(QString::fromUtf8(item.path.c_str())));
    else if (col == Column::Extension) {
      const auto dot = item.path.rfind('.');
      keys.push_back(text.add(dot == item.path.npos || item.kind == Kind::Folder ? QString()
                                      : QString::fromUtf8(item.path.c_str() + dot + 1)));
    } else keys.push_back(types[size_t(item.kind)]);
  }
  result.order = permutation(keys, text, sort.order, cancel);
}
}  // namespace FileSearch
