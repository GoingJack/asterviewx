#include "Scanner.h"

#include <fcntl.h>
#include <sys/attr.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/vnode.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <memory>

namespace FileSearch {
namespace {
constexpr size_t bufferSize = 256 * 1024;
constexpr uint32_t common = ATTR_CMN_NAME | ATTR_CMN_OBJTYPE | ATTR_CMN_FLAGS;

// Darwin packs the value fields on four-byte boundaries. The name offset
// is relative to attrreference_t, not the start of the record.
#pragma pack(push, 4)
struct VolumeEntry {
  uint32_t length;
  attrreference_t name;
  uint32_t type, flags;
  uint64_t id, parent;
};
struct Child {
  uint32_t length;
  attribute_set_t returned;
  uint32_t error;
  attrreference_t name;
  uint32_t type, flags;
};
struct NamedChild {
  uint32_t length;
  attribute_set_t returned;
  attrreference_t name;
  uint32_t type, flags;
};
#pragma pack(pop)

template <class T>
bool decode(const char* p, size_t remaining, T& entry, std::string& name) {
  if (remaining < sizeof(T)) return false;
  std::memcpy(&entry, p, sizeof(T));
  const auto& ref = entry.name;
  if (entry.length < sizeof(T) || entry.length > remaining ||
      ref.attr_dataoffset < 0 || ref.attr_length < 2) return false;
  const size_t offset = offsetof(T, name) + size_t(ref.attr_dataoffset);
  if (offset < sizeof(T) || offset + ref.attr_length > entry.length ||
      p[offset + ref.attr_length - 1]) return false;
  name.assign(p + offset, ref.attr_length - 1);
  return true;
}
}  // namespace

std::vector<Root> localRoots() {
  // APFS publishes the system/data pair as one tree through firmlinks.
  // Read each underlying mount once, never follow mount points in the walk.
  struct statfs data{};
  if (statfs(dataVolume, &data) == 0 && !std::strcmp(data.f_mntonname, dataVolume))
    return {{dataVolume, true}, {"/", true}};
  return {{"/", true}};
}

ScanReport scanVolume(const std::string& root, const std::atomic_bool& cancel,
                      const Receiver& receive) {
  ScanReport result{Method::Volume};
  struct statfs fs{};
  if (statfs(root.c_str(), &fs) || root != fs.f_mntonname)
    return {Method::Volume, 0, EINVAL};

  attrlist attributes{};
  attributes.bitmapcount = ATTR_BIT_MAP_COUNT;
  attributes.commonattr = common | ATTR_CMN_FILEID | ATTR_CMN_PARENTID;
  auto buffer = std::make_unique<char[]>(bufferSize);
  fssearchblock b{};
  b.returnattrs = &attributes;
  b.returnbuffer = buffer.get();
  b.returnbuffersize = bufferSize;
  b.maxmatches = 2048;
  b.timelimit.tv_usec = 80000;
  b.searchattrs.bitmapcount = ATTR_BIT_MAP_COUNT;
  uint32_t low = 4, high = 4;  // empty predicate, length words only
  b.searchparams1 = &low;
  b.sizeofsearchparams1 = sizeof(low);
  b.searchparams2 = &high;
  b.sizeofsearchparams2 = sizeof(high);

  searchstate state{};
  unsigned options = SRCHFS_START | SRCHFS_MATCHFILES | SRCHFS_MATCHDIRS;
  Batch batch;
  while (!cancel.load()) {
    unsigned long matches = 0;
    const int error = searchfs(root.c_str(), &b, &matches, 0x08000103, options, &state)
                          ? errno : 0;
    if (error && error != EAGAIN) return {Method::Volume, 0, error};
    options &= ~SRCHFS_START;
    batch.clear();
    size_t pos = 0;
    for (unsigned long i = 0; i < matches; ++i) {
      VolumeEntry e;
      Record item;
      if (!decode(buffer.get() + pos, bufferSize - pos, e, item.name))
        return {Method::Volume, 0, EIO};
      pos += e.length;
      if (e.flags & SF_FIRMLINK) continue;
      // searchfs uses APFS root ID 2 on both members of the volume group,
      // even where stat("/System/Volumes/Data") reports a synthetic inode.
      item.parent = e.parent == 2 ? 0 : e.parent;
      if (e.type == VDIR) item.directory = e.id;
      batch.emplace_back(std::move(item));
    }
    if (!batch.empty()) receive(batch);
    if (!error) break;
  }
  return result;
}

bool lookupNames(const std::string& path, const Names& names, Batch& entries,
                 const std::atomic_bool& cancel) {
  const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return false;
  struct Close { int fd; ~Close() { close(fd); } } closeDir{fd};
  attrlist attrs{};
  attrs.bitmapcount = ATTR_BIT_MAP_COUNT;
  attrs.commonattr = common | ATTR_CMN_RETURNED_ATTRS;
  attrs.dirattr = ATTR_DIR_MOUNTSTATUS;
  char bytes[4096];
  for (const auto& name : names) {
    if (cancel || name.empty() || name == "." || name == ".." || name.find('/') != name.npos)
      return false;
    if (getattrlistat(fd, name.c_str(), &attrs, bytes, sizeof(bytes),
                      FSOPT_NOFOLLOW | FSOPT_PACK_INVAL_ATTRS)) {
      if (errno == ENOENT) continue;
      return false;
    }
    NamedChild e{};
    Record item;
    if (!decode(bytes, sizeof(bytes), e, item.name) || item.name != name ||
        (e.returned.commonattr & common) != common) return false;
    if (e.flags & SF_FIRMLINK) continue;
    if (e.type == VDIR) {
      uint32_t mount;
      if (!(e.returned.dirattr & ATTR_DIR_MOUNTSTATUS) || e.length < sizeof(e) + sizeof(mount))
        return false;
      std::memcpy(&mount, bytes + sizeof(e), sizeof(mount));
      item.directory = 1;
      item.descend = !(mount & DIR_MNTSTATUS_MNTPOINT);
    }
    entries.emplace_back(std::move(item));
  }
  return true;
}

int listDirectory(const std::string& path, Batch& entries, const std::atomic_bool& cancel) {
  const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return errno;
  attrlist attrs{};
  attrs.bitmapcount = ATTR_BIT_MAP_COUNT;
  attrs.commonattr = common | ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_ERROR;
  attrs.dirattr = ATTR_DIR_MOUNTSTATUS;
  thread_local auto buffer = std::make_unique<char[]>(bufferSize);
  int error = 0;
  while (!cancel.load()) {
    const int count = getattrlistbulk(fd, &attrs, buffer.get(), bufferSize, FSOPT_PACK_INVAL_ATTRS);
    if (count < 0 && errno == EINTR) continue;
    if (count < 0) error = errno;
    if (count <= 0) break;
    size_t pos = 0;
    for (int i = 0; i < count; ++i) {
      Child e{};
      Record item;
      if (!decode(buffer.get() + pos, bufferSize - pos, e, item.name)) {
        error = EIO;
        break;
      }
      pos += e.length;
      if (e.error || !(e.returned.commonattr & ATTR_CMN_OBJTYPE)) {
        error = e.error ? int(e.error) : EIO;
        continue;
      }
      if (e.flags & SF_FIRMLINK) continue;
      if (e.type == VDIR) {
        // Only directory records carry this extra field, even with
        // FSOPT_PACK_INVAL_ATTRS. Non-directories go straight to the name.
        uint32_t mount = 0;
        if ((e.returned.dirattr & ATTR_DIR_MOUNTSTATUS) &&
            e.length >= sizeof(e) + sizeof(mount))
          std::memcpy(&mount, buffer.get() + pos - e.length + sizeof(e), sizeof(mount));
        item.directory = 1;
        item.descend = !(mount & DIR_MNTSTATUS_MNTPOINT);
      }
      entries.emplace_back(std::move(item));
    }
  }
  close(fd);
  return error;
}
}  // namespace FileSearch
