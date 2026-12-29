#include "Changes.h"

#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <sys/attr.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace FileSearch {
namespace {
const std::string dataPrefix = std::string(dataVolume) + "/";

bool onData(const std::string& path) {
  return path == dataVolume || path.rfind(dataPrefix, 0) == 0;
}

class Events final : public Monitor {
 public:
  Events(const Root& root, Changed handler)
      : changed(std::move(handler)), data(onData(root.path)) {}
  ~Events() override {
    if (stream) {
      if (started) FSEventStreamStop(stream);
      FSEventStreamInvalidate(stream);
      // Drain callbacks that still hold the stream's context before destroying it.
      dispatch_sync_f(queue, nullptr, [](void*) {});
      FSEventStreamRelease(stream);
    }
    dispatch_release(queue);
  }

  bool start(const std::string& path, dev_t device = 0,
             FSEventStreamEventId since = kFSEventStreamEventIdSinceNow) {
    const auto name = CFStringCreateWithFileSystemRepresentation(nullptr, path.c_str());
    if (!name) return false;
    const void* objects[] = {name};
    auto paths = CFArrayCreate(nullptr, objects, 1, &kCFTypeArrayCallBacks);
    CFRelease(name);
    FSEventStreamContext context{0, this, nullptr, nullptr, nullptr};
    if (device) {
      stream = FSEventStreamCreateRelativeToDevice(nullptr, &onChange, &context, device,
          paths, since, 0.05, kFSEventStreamCreateFlagFileEvents);
    } else {
      stream = FSEventStreamCreate(nullptr, &onChange, &context, paths, since, 0.25,
          kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagWatchRoot);
    }
    CFRelease(paths);
    if (!stream) return false;
    FSEventStreamSetDispatchQueue(stream, queue);
    started = FSEventStreamStart(stream);
    return started;
  }

  bool history(const std::atomic_bool& cancel) {
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(10);
    std::unique_lock<std::mutex> lock(mutex);
    while (!done && !cancel && steady_clock::now() < deadline)
      ready.wait_for(lock, milliseconds(50));
    return done && !cancel;
  }

  static void onChange(ConstFSEventStreamRef, void* context, size_t n, void* names,
                       const FSEventStreamEventFlags* flags, const FSEventStreamEventId*) {
    auto* self = static_cast<Events*>(context);
    const auto paths = static_cast<char**>(names);
    constexpr auto lost = kFSEventStreamEventFlagUserDropped | kFSEventStreamEventFlagKernelDropped |
                          kFSEventStreamEventFlagRootChanged | kFSEventStreamEventFlagEventIdsWrapped;
    constexpr auto interest = kFSEventStreamEventFlagItemCreated |
                              kFSEventStreamEventFlagItemRemoved | kFSEventStreamEventFlagItemRenamed;
    for (size_t i = 0; i < n; ++i) {
      const auto f = flags[i];
      if (f & lost) self->changed({}, Change::Subtree);
      if (f & kFSEventStreamEventFlagHistoryDone) {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->done = true;
        self->ready.notify_one();
        continue;
      }
      if (f && !(f & (interest | kFSEventStreamEventFlagMustScanSubDirs))) continue;
      std::string path(paths[i]);
      // A per-device stream returns mount-relative paths. A live stream for
      // the Data volume reports /Users, /private, etc. in their visible form.
      if (path.empty() || path.front() != '/')
        path = self->prefix + "/" + path;
      if (self->data && !onData(path))
        path = path == "/" ? dataVolume : dataVolume + path;
      while (path.size() > 1 && path.back() == '/') path.pop_back();
      if (f & kFSEventStreamEventFlagMustScanSubDirs) self->changed(path, Change::Subtree);
      if (!f) self->changed(path, Change::Children);  // older, directory-level history
      if (!(f & (interest | kFSEventStreamEventFlagMustScanSubDirs))) continue;
      // A directory can be replaced under the very same name between runs.
      if (f & kFSEventStreamEventFlagItemIsDir) self->changed(path, Change::Subtree);
      self->changed(std::move(path), Change::Entry);
    }
  }

  std::string prefix;
 private:
  Changed changed;
  const bool data;
  dispatch_queue_t queue = dispatch_queue_create("app.asterviewx.filename-events", DISPATCH_QUEUE_SERIAL);
  FSEventStreamRef stream = nullptr;
  bool started = false;
  std::mutex mutex;
  std::condition_variable ready;
  bool done = false;
};
}  // namespace

std::unique_ptr<Monitor> monitor(const Root& root, Changed changed) {
  struct statfs fs{};
  if (root.path == "/" && !statfs("/", &fs) && (fs.f_flags & MNT_RDONLY))
    return std::make_unique<Monitor>();
  auto events = std::make_unique<Events>(root, std::move(changed));
  if (!events->start(root.path)) return {};
  return events;
}

ChangePoint changePoint(const Root& root) {
  struct stat st{};
  struct statfs fs{};
  if (stat(root.path.c_str(), &st) || statfs(root.path.c_str(), &fs)) return {};
  attrlist attrs{};
  attrs.bitmapcount = ATTR_BIT_MAP_COUNT;
  attrs.volattr = ATTR_VOL_INFO | ATTR_VOL_UUID;
  struct { uint32_t size; uuid_t volume; } info{};
  if (getattrlist(root.path.c_str(), &attrs, &info, sizeof(info), 0) ||
      info.size != sizeof(info)) return {};
  ChangePoint point;
  point.identity.assign(reinterpret_cast<const char*>(info.volume), sizeof(info.volume));
  point.identity += ":" + std::to_string(st.st_ino) + ":" + std::to_string(st.st_birthtimespec.tv_sec)
      + ":" + std::to_string(st.st_birthtimespec.tv_nsec) + ":" + std::to_string(geteuid());
  // APFS presents a synthetic st_dev shared by the system/data pair. statfs
  // identifies the underlying mount. A new sealed system snapshot changes its
  // mount source, and cannot have file changes in place.
  if ((fs.f_flags & MNT_RDONLY) && !std::strcmp(fs.f_mntonname, "/")) {
    point.readOnly = true;
    point.identity += fs.f_mntfromname;
    return point;
  }
  auto uuid = FSEventsCopyUUIDForDevice(fs.f_fsid.val[0]);
  if (uuid) {
    const auto bytes = CFUUIDGetUUIDBytes(uuid);
    CFRelease(uuid);
    static_assert(sizeof(bytes) == sizeof(point.journal));
    std::memcpy(point.journal.data(), &bytes, sizeof(bytes));
    point.position = FSEventsGetCurrentEventId();
    if (!point.position || point.position == kFSEventStreamEventIdSinceNow) point.journal = {};
  }
  return point;
}

bool replayChanges(const Root& root, const ChangePoint& old, const ChangePoint& now,
                   const std::atomic_bool& cancel, const Changed& changed) {
  if (!now.covers(old)) return false;
  if (now.readOnly || old.position == now.position) return true;
  struct statfs fs{};
  if (!old.position || statfs(root.path.c_str(), &fs)) return false;
  std::string mount = fs.f_mntonname;
  // /Users/... and /System/Volumes/Data/Users/... address the same device.
  if (mount == "/" || (mount == dataVolume && !onData(root.path))) mount.clear();
  if (root.path.compare(0, mount.size(), mount)) return false;
  auto relative = root.path.substr(mount.size());
  if (!relative.empty() && relative.front() == '/') relative.erase(0, 1);
  bool complete = true;
  {
    Events history(root, [&](std::string path, Change kind) {
      if (path.empty()) complete = false;
      else if (complete && !cancel) changed(std::move(path), kind);
    });
    history.prefix = mount;
    if (!history.start(relative, fs.f_fsid.val[0], old.position)) return false;
    if (!history.history(cancel)) return false;
  }  // drain the serial callback queue before inspecting the result
  return complete;
}
}  // namespace FileSearch
