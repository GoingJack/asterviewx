#include "Cache.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#ifdef Q_OS_WIN
#include "Scanner_win.h"
#include <qt_windows.h>
#else
#include <CommonCrypto/CommonDigest.h>
#include <sys/mman.h>
#endif

#include <algorithm>
#include <cstring>
#include <limits>
#include <type_traits>

namespace FileSearch {
namespace {
constexpr char baseMagic[] = "AVXIDX02";
constexpr char patchMagic[] = "AVXDIF02";
constexpr char statsMagic[] = "AVXSTA01";
constexpr size_t hashSize = 32;
constexpr uint64_t maxFileSize = 128ull << 30;
std::mutex publishMutex;

bool indexFile(const QString& name) {
  static const QRegularExpression owned(
      QStringLiteral(R"(^avx-(?:folder|data|system|[A-Z])-[0-9a-f]{16}\.idx(?:\.delta|\.stats)?\z)"));
  return owned.match(name).hasMatch();
}

// A process killed during QSaveFile::write can leave a partial snapshot
// beside the intact one. Never load it. Confirm both the temporary suffix
// and the format signature before counting or removing an interrupted write.
bool interruptedWrite(const QFileInfo& file) {
  static const QRegularExpression suffix(QStringLiteral(R"(\.[a-zA-Z0-9]{6}\z)"));
  const auto name = file.fileName();
  if (!suffix.match(name).hasMatch() || !indexFile(file.completeBaseName()) ||
      !file.isFile() || file.isSymLink()) return false;
  QFile input(file.filePath());
  if (!input.open(QIODevice::ReadOnly)) return false;
  const auto magic = file.completeBaseName().endsWith(".delta") ? patchMagic :
                     file.completeBaseName().endsWith(".stats") ? statsMagic : baseMagic;
  return input.read(8) == QByteArray(magic, 8);
}

QFileInfoList storedFiles(const QDir& folder) {
  auto files = folder.entryInfoList({"avx-*.idx*"}, QDir::Files | QDir::Hidden);
  files.erase(std::remove_if(files.begin(), files.end(), [](const QFileInfo& file) {
    return !indexFile(file.fileName()) && !interruptedWrite(file);
  }), files.end());
  return files;
}

// A local, versioned format for the two little-endian desktop targets. No
// native pointers, Qt object layouts or unbounded string deserializers.
struct Header {
  char magic[8], key[32], generation[16];
  JournalId journal;
  uint64_t cursor, skipped;
  uint32_t size, edits, method, readOnly;
};
static_assert(sizeof(Header) == 104);
static_assert(Q_BYTE_ORDER == Q_LITTLE_ENDIAN);

Header header(const char* magic, const QByteArray& key, const QByteArray& generation,
              const ChangePoint& point, Method method, uint64_t skipped, uint32_t size) {
  Header h{};
  std::memcpy(h.magic, magic, sizeof(h.magic));
  std::memcpy(h.key, key.constData(), sizeof(h.key));
  std::memcpy(h.generation, generation.constData(), sizeof(h.generation));
  h.journal = point.journal;
  h.cursor = point.position;
  h.skipped = skipped;
  h.size = size;
  h.method = uint32_t(method);
  h.readOnly = uint32_t(point.readOnly);
  return h;
}

class Mapping {
 public:
  char* address = nullptr;
  size_t bytes = 0;

  ~Mapping() {
    if (!address) return;
#ifdef Q_OS_WIN
    UnmapViewOfFile(address);
#else
    munmap(address, bytes);
#endif
  }

  bool open(const QString& path) {
    const auto size = QFileInfo(path).size();
    if (size < qint64(sizeof(Header) + hashSize) ||
        uint64_t(size) > std::min<uint64_t>(SIZE_MAX, maxFileSize)) return false;
    bytes = size_t(size);
#ifdef Q_OS_WIN
    // A new generation always has its own path, even on volumes that keep
    // mapped files locked for deletion until the final view is released.
    const auto name = Win::extendedPath(path.toUtf8().toStdString());
    HANDLE file = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER actual{};
    const bool valid = GetFileSizeEx(file, &actual) && actual.QuadPart == size;
    HANDLE map = valid ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    CloseHandle(file);
    if (!map) return false;
    address = static_cast<char*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, bytes));
    CloseHandle(map);
    return address != nullptr;
#else
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() != size) return false;
    void* memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE, file.handle(), 0);
    if (memory == MAP_FAILED) return false;
    address = static_cast<char*>(memory);
    return true;
#endif
  }
};

// On Apple silicon Qt's bundled SHA-256 can take over a second per snapshot.
// CommonCrypto provides the same digest with platform acceleration.
class Checksum {
 public:
#ifdef Q_OS_MACOS
  Checksum() { CC_SHA256_Init(&context_); }
  void add(const char* data, int bytes) {
    CC_SHA256_Update(&context_, data, CC_LONG(bytes));
  }
  QByteArray result() {
    QByteArray value(CC_SHA256_DIGEST_LENGTH, '\0');
    CC_SHA256_Final(reinterpret_cast<unsigned char*>(value.data()), &context_);
    return value;
  }
 private:
  CC_SHA256_CTX context_{};
#else
  void add(const char* data, int bytes) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    hash_.addData(QByteArrayView(data, bytes));
#else
    hash_.addData(data, bytes);
#endif
  }
  QByteArray result() { return hash_.result(); }
 private:
  QCryptographicHash hash_{QCryptographicHash::Sha256};
#endif
};

class Reader {
 public:
  bool open(const QString& path, const char* magic, const QByteArray& key,
            const std::atomic_bool& cancel, bool verify = true) {
    if (!mapping->open(path)) return false;
    cursor = mapping->address;
    left = mapping->bytes - hashSize;
    if (!read(h) || std::memcmp(h.magic, magic, 8) || std::memcmp(h.key, key.constData(), 32) ||
        !h.size || (h.method != uint32_t(Method::Directory) && h.method != uint32_t(Method::Volume)))
      return false;
    if (verify) {
      Checksum hash;
      for (size_t pos = 0; pos < mapping->bytes - hashSize;) {
        if (cancel) return false;
        const auto n = std::min<size_t>(1024 * 1024, mapping->bytes - hashSize - pos);
        hash.add(mapping->address + pos, int(n));
        pos += n;
      }
      if (std::memcmp(hash.result().constData(), cursor + left, hashSize)) return false;
    }
    return true;
  }

  template <typename T>
  bool read(T& value) {
    const auto* data = take(sizeof(T));
    if (!data) return false;
    std::memcpy(&value, data, sizeof(T));
    return true;
  }

  char* take(size_t size) {
    if (size > left) return nullptr;
    auto* data = cursor;
    cursor += size;
    left -= size;
    return data;
  }

  bool retries(std::vector<std::string>& paths) {
    uint32_t count;
    if (!read(count) || count > 4096) return false;
    paths.clear();
    while (count--) {
      uint32_t bytes;
      if (!read(bytes) || !bytes || bytes > 128 * 1024) return false;
      const auto* path = take(bytes);
      if (!path || std::memchr(path, 0, bytes)) return false;
      paths.emplace_back(path, bytes);
    }
    return !left;
  }

  std::shared_ptr<Mapping> mapping = std::make_shared<Mapping>();
  Header h{};
  char* cursor = nullptr;
  size_t left = 0;
};

class Writer {
 public:
  explicit Writer(const QString& path) : file(path) {}
  bool begin(const Header& h) {
    if (!file.open(QIODevice::WriteOnly)) return false;
#ifndef Q_OS_WIN
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) return false;
#endif
    return write(h);
  }
  bool append(const char* bytes, size_t count) {
    if (!count) return true;
    if (count > INT_MAX || file.write(bytes, qint64(count)) != qint64(count)) return false;
    hash.add(bytes, int(count));
    return true;
  }
  template <typename T>
  bool write(const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    return append(reinterpret_cast<const char*>(&value), sizeof(T));
  }
  bool retries(const std::vector<std::string>& paths) {
    if (paths.size() > 4096 || !write(uint32_t(paths.size()))) return false;
    for (const auto& path : paths)
      if (path.empty() || path.size() > 128 * 1024 || !write(uint32_t(path.size())) ||
          !append(path.data(), path.size())) return false;
    return true;
  }
  bool publish(const std::atomic_bool& cancel) {
    if (file.write(hash.result()) != qint64(hashSize)) return false;
    std::lock_guard<std::mutex> lock(publishMutex);
    return !cancel && file.commit();
  }

 private:
  QSaveFile file;
  Checksum hash;
};

bool prepare(const QString& path) {
  const auto folder = QFileInfo(path).absolutePath();
  if (!QDir().mkpath(folder) || QFileInfo(folder).isSymLink()) return false;
#ifndef Q_OS_WIN
  if (!QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                    QFileDevice::ExeOwner)) return false;
#endif
  return true;
}

// One slot per startup volume and one for the last chosen folder. The header
// binds each slot to the exact root, device identity and requested backend.
QString slot(const Root& root) {
  if (!root.volume) return QStringLiteral("folder");
#ifdef Q_OS_WIN
  if (root.path.size() == 3 && root.path[1] == ':' && root.path[2] == '/' &&
      root.path[0] >= 'A' && root.path[0] <= 'Z') return QChar::fromLatin1(root.path[0]);
#else
  if (root.path == dataVolume) return QStringLiteral("data");
  if (root.path == "/") return QStringLiteral("system");
#endif
  return {};
}
}  // namespace

QString Cache::defaultDirectory() {
  const auto base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  return base.isEmpty() ? QString() : QDir(base).filePath("file-search");
}

bool Cache::clear(const QString& directory) {
  if (directory.isEmpty()) return true;
  std::lock_guard<std::mutex> lock(publishMutex);
  const QDir folder(directory);
  if (!folder.exists()) return true;
  if (QFileInfo(directory).isSymLink() || !folder.isReadable()) return false;
  bool ok = true;
  for (const auto& file : storedFiles(folder)) ok &= QFile::remove(file.filePath());
  return ok;
}

qint64 Cache::diskBytes(const QString& directory) {
  if (directory.isEmpty() || QFileInfo(directory).isSymLink()) return 0;
  qint64 bytes = 0;
  for (const auto& file : storedFiles(QDir(directory))) bytes += file.size();
  return bytes;
}

Cache::Cache(const QString& directory, const Root& root, Method requested, const ChangePoint& now)
    : saved_(now) {
  // The journal replay tracks names only. Reuse saved metadata exclusively
  // on drives that will verify all directories before declaring readiness.
  cacheStats_ = root.volume && !now.available() && !now.readOnly;
  const auto name = slot(root);
  if (directory.isEmpty() || name.isEmpty() || now.identity.empty() ||
      QFileInfo(directory).isSymLink()) return;
  const QDir folder(directory);
  const auto prefix = "avx-" + name + "-";
  prefix_ = folder.absoluteFilePath(prefix);
  const auto files = folder.entryList({prefix + "*.idx"}, QDir::Files, QDir::Name | QDir::Reversed);
  for (const auto& file : files) {
    if (!indexFile(file)) continue;
    revision_ = file.mid(prefix.size(), 16).toULongLong(nullptr, 16);
    path_ = folder.absoluteFilePath(file);
    break;
  }
  const QByteArray scope = QByteArray::number(Index::blockSize) + '\0' +
      QByteArray::fromStdString(root.path) + '\0' + char(requested) +
      QByteArray::fromStdString(now.identity);
  key_ = QCryptographicHash::hash(scope, QCryptographicHash::Sha256);
}

bool Cache::exists() const { return !path_.isEmpty() && QFileInfo::exists(path_); }

void Cache::retirePrevious() const {
  const QFileInfo prefix(prefix_);
  const auto folder = prefix.absoluteDir();
  for (const auto& file : storedFiles(folder)) {
    const auto name = file.fileName();
    if (!name.startsWith(prefix.fileName())) continue;
    const auto rev = name.mid(prefix.fileName().size(), 16).toULongLong(nullptr, 16);
    if (rev < revision_ || !indexFile(name)) QFile::remove(file.filePath());
  }
}

bool Cache::load(Index& index, const std::atomic_bool& cancel) {
  if (!exists() || !restore(index, cancel, false)) return false;
  if (cacheStats_ && index.tracksStats()) mapStats(index, cancel);
  retirePrevious();
  return true;
}

// Optional accelerator, independent of the name index and its delta. A
// missing, damaged or mismatched file is equivalent to an older installation.
// The final block is padded with unread keys so a later append is safe.
bool Cache::mapStats(Index& index, const std::atomic_bool& cancel) {
  static_assert(sizeof(FileStats) == 16 && std::is_trivially_copyable_v<FileStats>);
  Reader input;
  if (!input.open(path_ + ".stats", statsMagic, key_, cancel) ||
      std::memcmp(input.h.generation, generation_.constData(), sizeof(input.h.generation)) ||
      input.h.size < index.baseSize_ || input.h.size > index.size_ || input.h.edits ||
      input.h.method != uint32_t(method_)) return false;
  const auto blocks = (size_t(input.h.size) - 1) / Index::blockSize + 1;
  const auto bytes = Index::blockSize * sizeof(FileStats);
  if (input.left % bytes || input.left / bytes != blocks) return false;
  std::lock_guard<std::mutex> lock(index.mutex_);
  for (size_t i = 0; i < blocks; ++i) {
    auto& block = index.blocks_[i];
    block.mappedStats = reinterpret_cast<const FileStats*>(input.take(bytes));
    block.stats.reset();
  }
  index.statsMapping_ = input.mapping;
  return true;
}

void Cache::saveStats(Index& index, const std::atomic_bool& cancel) {
  if (!cacheStats_ || !index.tracksStats() || cancel ||
      std::none_of(index.blocks_.begin(), index.blocks_.end(),
                   [](const auto& block) { return block.fileStats() != nullptr; })) return;
  Writer out(path_ + ".stats");
  if (!out.begin(header(statsMagic, key_, generation_, saved_, method_, 0, index.size_))) return;
  auto empty = std::make_unique<FileStats[]>(Index::blockSize);
  for (const auto& block : index.blocks_) {
    const auto* data = block.fileStats();
    if (cancel || !out.append(reinterpret_cast<const char*>(data ? data : empty.get()),
                              Index::blockSize * sizeof(FileStats))) return;
  }
  if (out.publish(cancel)) mapStats(index, cancel);
}

bool Cache::restore(Index& index, const std::atomic_bool& cancel, bool justWritten) {
  static_assert(sizeof(Index::Entry) == 24 && std::is_trivially_copyable_v<Index::Entry>);
  constexpr auto blockSize = Index::blockSize;
  Reader base;
  if (!base.open(path_, baseMagic, key_, cancel, !justWritten) || base.h.edits ||
      base.h.size > base.left / sizeof(Index::Entry)) return false;

  // Build a detached view. Readers see either the previous valid tree or the
  // entire new one, never unvalidated offsets or a partially applied patch.
  Index next(index.root(), index.tracksStats());
  next.blocks_.clear();
  next.mapping_ = base.mapping;
  next.size_ = next.baseSize_ = base.h.size;
  for (uint32_t remaining = next.size_; remaining;) {
    if (cancel) return false;
    const auto n = std::min(remaining, blockSize);
    auto& b = next.blocks_.emplace_back(false);
    if (!base.read(b.textBytes) || b.textBytes > uint64_t(n) * UINT16_MAX) return false;
    b.mapped = reinterpret_cast<Index::Entry*>(base.take(n * sizeof(Index::Entry)));
    b.mappedText = base.take((size_t(b.textBytes) + 3) & ~size_t(3));
    if (!b.mapped || !b.mappedText) return false;
    remaining -= n;
  }
  std::vector<std::string> retry;
  if (!base.retries(retry)) return false;
  auto h = base.h;
  if (!justWritten && QFileInfo::exists(path_ + ".delta")) {
    Reader patch;
    if (!patch.open(path_ + ".delta", patchMagic, key_, cancel)) return false;
    // A crash after replacing the base can leave the preceding generation's
    // sidecar. The new base already contains its own earlier, safe cursor.
    if (!std::memcmp(patch.h.generation, h.generation, sizeof(h.generation))) {
      const auto& p = patch.h;
      if (p.size < h.size || uint64_t(p.size - h.size) + p.edits > Index::patchLimit ||
          p.method != h.method || p.readOnly != h.readOnly || p.journal != h.journal ||
          p.cursor < h.cursor) return false;
      for (uint32_t j = 0; j < p.edits; ++j) {
        uint32_t id;
        Index::Entry row{};
        if (!patch.read(id) || id >= next.baseSize_ || !patch.read(row)) return false;
        next.edit(id) = row;
      }
      while (next.size_ < p.size) {
        Index::Entry row{};
        if (!patch.read(row)) return false;
        auto* text = patch.take(row.length);
        if (!text) return false;
        const auto id = next.allocate();
        auto& names = next.blocks_.back().names;
        row.offset = uint32_t(names.size());
        names.insert(names.end(), text, text + row.length);
        next.edit(id) = row;
      }
      if (!patch.retries(retry)) return false;
      h = p;
    }
  }
  if (justWritten) {
    next.counts_ = index.counts();
    if (index.tracksStats() && index.size_ != next.size_) {
      // Compaction assigns new IDs in live-row order. Carry the in-memory
      // sort columns across that same renumbering on the single writer.
      uint32_t target = 1;
      for (uint32_t id = 1; id < index.size_; ++id) {
        if (!(id % blockSize) && cancel) return false;
        if (index.at(id).kind == Kind::All) continue;
        const auto* data = index.blocks_[id / blockSize].fileStats();
        if (data) next.setStats(target, data[id % blockSize]);
        ++target;
      }
    }
  } else if (!validate(next, cancel)) return false;
  if (cancel) return false;

  generation_ = QByteArray(h.generation, sizeof(h.generation));
  retry_ = std::move(retry);
  saved_.journal = h.journal;
  saved_.position = h.cursor;
  saved_.readOnly = h.readOnly;
  method_ = Method(h.method);
  skipped_ = h.skipped;
  std::lock_guard<std::mutex> lock(index.mutex_);
  if (!justWritten || index.size_ != next.size_) {
    ++index.generation_;
    index.statsMapping_.reset();
  } else if (index.tracksStats()) {
    for (size_t i = 0; i < index.blocks_.size(); ++i) {
      next.blocks_[i].stats = std::move(index.blocks_[i].stats);
      next.blocks_[i].mappedStats = index.blocks_[i].mappedStats;
    }
  }
  index.blocks_.swap(next.blocks_);
  index.mapping_.swap(next.mapping_);
  index.modified_.swap(next.modified_);
  index.baseSize_ = next.baseSize_;
  index.size_ = next.size_;
  index.counts_ = next.counts_;
  index.building_ = false;
  return true;
}

bool Cache::validate(Index& index, const std::atomic_bool& cancel) const {
  if (index.at(0).kind != Kind::All || index.at(0).parent || index.at(0).next) return false;
  for (uint32_t i = 1; i < index.size_; ++i) {
    if (!(i % Index::blockSize) && cancel) return false;
    const auto& row = index.at(i);
    if (row.kind == Kind::All) continue;
    if (row.kind > Kind::Other || !row.length ||
        uint64_t(row.offset) + row.length > index.blocks_[i / Index::blockSize].bytes()) return false;
    const auto name = index.name(i);
    if (name == "." || name == ".." || name.find('/') != name.npos ||
        name.find('\0') != name.npos) return false;
#ifdef Q_OS_WIN
    if (name.find('\\') != name.npos || name.find(':') != name.npos) return false;
#endif
    if (row.kind == Kind::Folder) ++index.counts_.folders;
    else if (row.first) return false;
    else ++index.counts_.files;
  }
  // Ensure every live record is reachable exactly once, with no cycle,
  // out-of-range link, tombstone or mismatched parent in a sibling chain.
  uint64_t visited = 0;
  const auto expected = index.counts_.total();
  uint32_t parent = 0, id = index.at(0).first;
  while (id) {
    if (!(visited % Index::blockSize) && cancel) return false;
    if (id >= index.size_ || ++visited > expected) return false;
    const auto& row = index.at(id);
    if (row.kind == Kind::All || row.parent != parent) return false;
    if (row.first) {
      parent = id;
      id = row.first;
    } else {
      id = row.next;
      while (!id && parent) {
        id = index.at(parent).next;
        parent = index.at(parent).parent;
      }
    }
  }
  return visited == expected;
}

bool Cache::save(Index& index, const ChangePoint& point, Method method, uint64_t skipped,
                 const std::atomic_bool& cancel) {
  if (!valid() || index.building_ || cancel || saved_.identity != point.identity ||
      revision_ == UINT64_MAX || !prepare(prefix_)) return false;
  const auto generation = QUuid::createUuid().toRfc4122();
  const auto size = uint32_t(index.counts().total() + 1);
  // QSaveFile publishes the next generation atomically. The old one remains
  // usable through a crash or cancellation and may still be mapped on Windows.
  const auto next = prefix_ + QString("%1.idx").arg(qulonglong(revision_ + 1), 16, 16, QChar('0'));
  Writer out(next);
  if (!out.begin(header(baseMagic, key_, generation, point, method, skipped, size))) return false;
  auto writeBlock = [&](const Index::Block& block, uint32_t n) {
    const auto bytes = uint32_t(block.bytes());
    return out.write(bytes) && out.append(reinterpret_cast<const char*>(block.rows()),
                                         size_t(n) * sizeof(Index::Entry)) &&
           out.append(block.text(), bytes) && out.append("\0\0\0", (4 - bytes % 4) % 4);
  };

  if (size == index.size_) {
    auto remaining = size;
    for (const auto& block : index.blocks_) {
      const auto n = std::min(Index::Id(remaining), Index::blockSize);
      if (cancel || !writeBlock(block, n)) return false;
      remaining -= n;
    }
  } else {
    // Compact deleted rows without walking the filesystem or building another
    // full tree. The old view remains searchable until the atomic swap.
    IndexBuffer<uint32_t> ids(index.size_);
    uint32_t count = 1;
    for (uint32_t i = 1; i < index.size_; ++i) {
      if (!(i % Index::blockSize) && cancel) return false;
      if (index.at(i).kind != Kind::All) ids[i] = count++;
    }
    if (count != size) return false;
    Index::Block packed;
    for (uint32_t i = 0; i < index.size_; ++i) {
      if (i && !ids[i]) continue;
      auto row = index.at(i);
      row.first = ids[row.first];
      row.parent = ids[row.parent];
      row.next = ids[row.next];
      if (i) {
        auto text = index.name(i);
        row.offset = uint32_t(packed.names.size());
        packed.names.insert(packed.names.end(), text.begin(), text.end());
      }
      packed.entries.push_back(row);
      if (packed.entries.size() == Index::blockSize || ids[i] == size - 1) {
        if (cancel || !writeBlock(packed, uint32_t(packed.entries.size()))) return false;
        packed.entries.clear();
        packed.names.clear();
      }
    }
  }
  if (!out.retries(retry_) || !out.publish(cancel)) return false;
  path_ = next;
  ++revision_;
  if (!restore(index, cancel, true)) return false;
  saveStats(index, cancel);
  retirePrevious();
  return true;
}

bool Cache::checkpoint(Index& index, const ChangePoint& point, const std::atomic_bool& cancel,
                       std::vector<std::string> retry) {
  if (!valid() || cancel || generation_.isEmpty() || !index.baseSize_ ||
      point.identity != saved_.identity) return false;
  const bool sameRetries = retry == retry_;
  retry_ = std::move(retry);
  const auto appended = index.size_ - index.baseSize_;
  const auto limit = std::clamp(index.baseSize_ / 8, 256u, Index::patchLimit);
  if (index.modified_.size() + appended > limit ||
      point.journal != saved_.journal || point.position < saved_.position)
    return save(index, point, method_, skipped_, cancel);
  if (point.position == saved_.position && !appended && index.modified_.empty() && sameRetries) {
    if (!index.statsMapping_) saveStats(index, cancel);
    return true;
  }
  auto h = header(patchMagic, key_, generation_, point, method_, skipped_, index.size_);
  h.edits = uint32_t(index.modified_.size());
  Writer out(path_ + ".delta");
  if (!out.begin(h)) return false;
  for (const auto id : index.modified_)
    if (cancel || !out.write(id) || !out.write(index.at(id))) return false;
  for (uint32_t id = index.baseSize_; id < index.size_; ++id) {
    const auto name = index.name(id);
    if (cancel || !out.write(index.at(id)) || !out.append(name.data(), name.size())) return false;
  }
  if (!out.retries(retry_) || !out.publish(cancel)) return false;
  saved_ = point;
  if (!index.statsMapping_) saveStats(index, cancel);
  return true;
}
}  // namespace FileSearch
