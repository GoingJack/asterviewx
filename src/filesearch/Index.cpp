#include "Index.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace FileSearch {
namespace {
Kind fileKind(std::string_view name) {
  const auto dot = name.rfind('.');
  if (dot == name.npos || dot + 1 == name.size() || name.size() - dot > 8) return Kind::Other;
  char ext[10] = {' '};
  size_t len = 1;
  for (const unsigned char c : name.substr(dot + 1))
    ext[len++] = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
  ext[len++] = ' ';
  const std::string_view key(ext, len);
  static constexpr std::string_view groups[] = {
      " mp4 mkv mov avi webm flv m4v ts mts mpeg mpg wmv m2ts 3gp ",
      " jpg jpeg png gif bmp webp tif tiff heic heif avif raw svg ico psd ",
      " mp3 m4a wav flac aac ogg opus aiff wma alac caf ",
      " pdf txt md doc docx xls xlsx ppt pptx csv rtf odt pages numbers key epub ",
      " zip rar 7z tar gz bz2 xz tgz dmg iso "};
  for (size_t i = 0; i < std::size(groups); ++i)
    if (groups[i].find(key) != key.npos) return Kind(int(Kind::Video) + int(i));
  return Kind::Other;
}
}  // namespace

// A cheap negative filter for substring matching. Collisions only make
// the exact matcher do more work. Non-ASCII case folding is handled there.
uint32_t nameMask(std::string_view name) {
  uint32_t mask = 0;
  for (unsigned char c : name) {
    const unsigned lower = c | 32u;
    mask |= 1u << (lower >= 'a' && lower <= 'z' ? lower - 'a' : 26 + c % 6);
  }
  return mask;
}

Index::Block::Block(bool allocate) {
  if (!allocate) return;
  entries.reserve(blockSize);
  names.reserve(blockSize * 32);
}

void Index::Block::detachRows(Id used) {
  if (mapped) {
    entries.reserve(blockSize);
    entries.assign(mapped, mapped + used);
    mapped = nullptr;
  }
}

void Index::Block::grow(Id used) {
  detachRows(used);
  if (mappedText) {
    names.reserve(std::max(textBytes, blockSize * 32));
    names.assign(mappedText, mappedText + textBytes);
    mappedText = nullptr;
  }
  entries.emplace_back();
}

Index::Index(std::string root, bool trackStats)
    : root_(std::move(root)), trackStats_(trackStats) { reset(); }

void Index::reset() {
  std::lock_guard<std::mutex> lock(mutex_);
  ++generation_;
  blocks_.clear();
  mapping_.reset();
  statsMapping_.reset();
  baseSize_ = 0;
  modified_.clear();
  dirs_.clear();
  size_ = 0;
  counts_ = {};
  building_ = true;
  allocate();  // 0 is the implicit root and the end of each linked list.
}

Index::Id Index::allocate() {
  if (size_ == std::numeric_limits<Id>::max()) throw std::length_error("File index is full");
  if (!(size_ % blockSize)) blocks_.emplace_back();
  blocks_.back().grow(size_ % blockSize);
  return size_++;
}

Index::Entry& Index::edit(Id i) {
  // A large subtree removal will be compacted. Beyond that threshold no
  // additional per-row bookkeeping is needed.
  if (i < baseSize_ && modified_.size() <= patchLimit) modified_.insert(i);
  auto& block = blocks_[i / blockSize];
#ifdef _WIN32
  if (block.mapped) block.detachRows(std::min(blockSize, size_ - i / blockSize * blockSize));
#endif
  return block.rows()[i % blockSize];
}

Index::Id Index::directory(uint64_t key) {
  if (!key) return 0;
  const auto pair = dirs_.try_emplace(key, 0);
  if (pair.second) pair.first->second = allocate();
  return pair.first->second;
}

void Index::setStats(Id id, const FileStats& stats) {
  if (!trackStats_ || stats.modified == FileStats::unread) return;
  auto& block = blocks_[id / blockSize];
  const auto pos = id % blockSize;
  const auto* old = block.fileStats();
  if (old && old[pos].modified == stats.modified && old[pos].bytes == stats.bytes) return;
  if (!block.stats) {
    block.stats = std::make_unique<FileStats[]>(blockSize);
    if (old) std::copy_n(old, blockSize, block.stats.get());
  }
  block.stats[pos] = stats;
  ++statsRevision_;
}

void Index::insert(Id i, Id parent, const Record& record) {
  auto& entry = edit(i);
  if (entry.kind != Kind::All || i == parent) return;
  // A directory may have moved while a volume was enumerated. Attaching
  // a placeholder below one of its own children would create a cycle.
  if (entry.first) {
    for (Id p = parent; p; p = at(p).parent)
      if (p == i) return;
  }
  entry.parent = parent;
  entry.next = at(parent).first;
  edit(parent).first = i;
  auto& names = blocks_[i / blockSize].names;
  entry.offset = uint32_t(names.size());
  entry.length = uint16_t(record.name.size());
  names.insert(names.end(), record.name.begin(), record.name.end());
  entry.mask = nameMask(record.name);
  if (std::any_of(record.name.begin(), record.name.end(),
                  [](unsigned char c) { return c >= 128; })) entry.flags |= Unicode;
  if (!record.descend) entry.flags |= Boundary;
#ifdef _WIN32
  setStats(i, record.stats);
#endif
  if (record.directory) {
    entry.kind = Kind::Folder;
    ++counts_.folders;
  } else {
    entry.kind = fileKind(record.name);
    ++counts_.files;
  }
}

void Index::append(const Batch& batch) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& r : batch) {
    if (r.name.empty() || r.name.size() > UINT16_MAX || r.name == "." || r.name == ".." ||
        r.name.find('/') != r.name.npos) continue;
    const Id parent = directory(r.parent);
    insert(r.directory ? directory(r.directory) : allocate(), parent, r);
  }
}

std::string_view Index::name(Id i) const {
  const auto& row = at(i);
  return {blocks_[i / blockSize].text() + row.offset, row.length};
}

std::string Index::absolute(Id i) const {
  std::vector<Id> chain;
  size_t length = root_.size();
  for (; i; i = at(i).parent) {
    if (at(i).kind == Kind::All || chain.size() >= 4096) return {};
    chain.push_back(i);
    length += 1 + at(i).length;
  }
  std::string path;
  path.reserve(length);
  path += root_;
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    if (path.back() != '/') path += '/';
    path += name(*it);
  }
  return path;
}

void Index::removeTree(Id i) {
  std::vector<Id> pending{i};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    auto& e = edit(id);
    for (Id j = e.first; j; j = at(j).next) pending.push_back(j);
    if (e.kind == Kind::Folder) --counts_.folders;
    else if (e.kind != Kind::All) --counts_.files;
    e.kind = Kind::All;
    e.first = 0;
  }
}

Counts Index::finish() {
  std::lock_guard<std::mutex> lock(mutex_);
  // A busy or protected volume can return a child but omit its ancestor.
  // Never present such entries as if they lived at the root.
  const uint64_t before = counts_.total();
  for (const auto& d : dirs_) {
    if (at(d.second).kind == Kind::All && at(d.second).first) removeTree(d.second);
  }
  counts_.missing += before - counts_.total();
  decltype(dirs_){}.swap(dirs_);
  building_ = false;
  return counts_;
}

Counts Index::counts() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return counts_;
}

uint32_t Index::generation() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return generation_;
}

uint64_t Index::statsRevision() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return statsRevision_;
}

Item Index::item(uint32_t row, uint32_t generation, PathPart part) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (generation != generation_ || !row || row >= size_ || at(row).kind == Kind::All) return {};
  const auto& entry = at(row);
  if (part == PathPart::Name) return {std::string(name(row)), entry.kind, entry.parent};
  return {absolute(part == PathPart::Parent ? entry.parent : row), entry.kind, entry.parent};
}
}  // namespace FileSearch
