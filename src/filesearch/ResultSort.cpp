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
    const auto ticks = quint64(time.dwHighDateTime) << 32 | time.dwLowDateTime;
    return ticks ? qint64(ticks / 10000) - 11644473600000LL : Details::unknown;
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

namespace {
#ifdef Q_OS_WIN
// An unfiltered index normally visits siblings consecutively. One directory
// read supplies the same metadata as thousands of separate attribute calls.
// For scattered MFT rows, short runs and narrow searches use direct probes.
class DirectoryDetails {
 public:
  Details read(const std::string& path, const std::atomic_bool& cancel) {
    const auto start = path.rfind('/') + 1;
    if (start != prefix_.size() || path.compare(0, start, prefix_)) {
      prefix_.assign(path, 0, start);
      seen_ = 0;
      entries_.clear();
    }
    if (++seen_ == 4) {
      WIN32_FIND_DATAW data{};
      const auto pattern = Win::extendedPath(prefix_ + "*");
      HANDLE handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                       FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
      if (handle != INVALID_HANDLE_VALUE) {
        do {
          if (cancel || entries_.size() >= 65536) break;
          auto name = Win::utf8(data.cFileName, int(wcslen(data.cFileName)));
          entries_.emplace(std::move(name), windowsDetails(data));
        } while (FindNextFileW(handle, &data));
        FindClose(handle);
      }
    }
    if (!entries_.empty()) {
      const auto found = entries_.find(path.substr(start));
      if (found != entries_.end()) return found->second;
    }
    return readDetails(path);
  }

 private:
  std::string prefix_;
  size_t seen_ = 0;
  std::unordered_map<std::string, Details> entries_;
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

IndexBuffer<qint64> metadataKeys(const Result& result, Column column,
                                 const std::atomic_bool& cancel, SortCache* cache) {
  IndexBuffer<qint64> keys;
  keys.reserve(result.count);
#ifdef Q_OS_WIN
  DirectoryDetails folder;
#endif
  constexpr auto unread = (std::numeric_limits<qint64>::max)();
  for (const auto& rank : result.ranks) {
    for (const auto& group : rank) {
      if (!group.size()) continue;
      // Full searches have compact, ascending ID runs. Retain one scalar
      // per ID only for large dense catalogs, never for sparse matches.
      IndexBuffer<qint64>* saved = nullptr;
      if (cache && !group.runs.empty() && group.size() >= 4096) {
        const size_t size = size_t(group.idAt(group.size() - 1)) + 1;
        if (size <= group.size() * 2) {
          auto& entry = cache->catalogs[group.catalog.get()];
          if (entry.generation != group.generation) entry = {group.generation, {}};
          entry.values.resize(size, unread);
          saved = &entry.values;
        }
      }
      for (size_t row = 0; row < group.size(); ++row) {
        if (cancel) return {};
        const auto id = group.idAt(row);
        if (saved && (*saved)[id] != unread) {
          keys.push_back((*saved)[id]);
          continue;
        }
        const auto item = group.catalog->item(id, group.generation);
        auto value = Details::unknown;
        if (!item.path.empty() && !(column == Column::Size && item.kind == Kind::Folder)) {
#ifdef Q_OS_WIN
          const auto info = group.runs.empty() ? readDetails(item.path) : folder.read(item.path, cancel);
#else
          const auto info = readDetails(item.path);
#endif
          value = info.value(column);
        }
        if (saved) (*saved)[id] = value;
        keys.push_back(value);
      }
    }
  }
  return keys;
}
}  // namespace

void sortResults(Result& result, Sort sort, const std::atomic_bool& cancel, SortCache* cache) {
  result.order.clear();
  const auto col = sort.column;
  if (cache && cache->column != col) *cache = {col, {}};
  if (col == Column::Relevance || result.count < 2 || cancel) return;
  if (col == Column::Location) {
    result.order = byLocation(result, sort.order, cancel);
    return;
  }
  if (col != Column::Name && col != Column::Extension && col != Column::Type) {
    const auto keys = metadataKeys(result, col, cancel, cache);
    if (!cancel) result.order = permutation(keys, {}, sort.order, cancel);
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
