#include "Engine.h"

#include <QDir>
#include <QFileInfo>
#include <QRunnable>

#include <map>

using namespace FileSearch;
namespace {
class Task final : public QRunnable {
 public:
  explicit Task(std::function<void()> job) : job_(std::move(job)) {}
  void run() override { job_(); }
 private:
  std::function<void()> job_;
};

bool under(const std::string& path, const std::string& root) {
  return !root.empty() && !path.compare(0, root.size(), root) &&
      (path.size() == root.size() || root.back() == '/' || path[root.size()] == '/');
}

struct Changes {
  struct Pending {
    bool recursive = false, all = false;
    Names names;
  };
  std::map<std::string, Pending> folders;
  size_t names = 0;
  bool lost = false;

  void add(std::string path, Change kind, size_t limit) {
    if (lost) return;
    if (path.empty() || folders.size() >= limit) {
      lost = true;
      folders.clear();
      return;
    }
    std::string name;
    if (kind == Change::Entry) {
      const auto slash = path.rfind('/');
      if (slash == path.npos || slash + 1 == path.size()) return;
      name = path.substr(slash + 1);
      path.resize(slash ? slash : 1);
#ifdef Q_OS_WIN
      if (path.size() == 2 && path[1] == ':') path += '/';
#endif
    }
    auto& change = folders[std::move(path)];
    if (kind == Change::Subtree) change.recursive = true;
    if (change.all) return;
    if (kind == Change::Entry && change.names.size() < 128 && names < limit * 2) {
      if (change.names.insert(std::move(name)).second) ++names;
    } else {
      change.all = true;
      names -= change.names.size();
      change.names.clear();
    }
  }

  bool apply(Index& index, const std::atomic_bool& cancel, std::vector<std::string>& retry) const {
    bool changed = false;
    std::string subtree;
    for (const auto& [path, change] : folders) {
      if (cancel) break;
      if (under(path, subtree)) continue;
      changed |= index.refresh(path, cancel, change.recursive, &retry,
                               change.all ? nullptr : &change.names);
      if (change.recursive) subtree = path;
    }
    return changed;
  }
};
}  // namespace

struct FileSearchEngine::Session {
  struct Volume {
    Root root;
    std::unique_ptr<Cache> cache;
    bool dirty = false;
    bool loaded = false;
  };
  Catalogs indexes;
  SortCache sortCache;  // owned by the serial query queue
  uint64_t sortRevision = 0;
  std::vector<Volume> volumes;
  std::vector<std::string> ignored;
  std::atomic_bool cancel{false}, stale{false}, needsSave{false};
  std::atomic_bool volume{false}, directory{false};
  std::atomic_bool restored{false}, scanned{false}, verified{false}, cacheFailed{false};
  std::atomic<Phase> phase{Phase::Idle};
  std::atomic<uint64_t> indexed{0}, skipped{0}, replayed{0};
  std::atomic<int> failures{0};
  std::mutex mutex;
  std::vector<Changes> pending;

  bool within(size_t i, const std::string& path) const {
    if (path.empty()) return true;  // coverage lost
    if (!under(path, volumes[i].root.path)) return false;
    for (const auto& own : ignored)
      if (under(path, own)) return false;
    return true;
  }

  void changed(size_t i, std::string path, Change kind) {
    if (cancel || !within(i, path)) return;
    if (path.empty()) stale = true;
    std::lock_guard<std::mutex> lock(mutex);
    pending[i].add(std::move(path), kind, 4096);
  }

  // Capture the *end* of the interval before replay. Never advance a saved
  // cursor just because the live queue appears empty: a callback may be late.
  bool synchronize(size_t i, const ChangePoint& now, bool startup, bool lostLive = false) {
    auto& v = volumes[i];
    auto& table = *indexes[i];
    Changes history;
    bool changed = false;
    std::vector<std::string> unreadable;
    const auto collect = [&](std::string path, Change kind) {
      if (within(i, path)) history.add(std::move(path), kind, 65536);
    };
    if (startup) phase = Phase::Updating;
    if (v.cache) {
      // Keep transient permission or I/O failures alongside the cursor. One
      // inaccessible directory must not pin every other change to an old log.
      for (const auto& path : v.cache->retry()) {
        if (path != v.root.path) collect(path, Change::Entry);
        collect(path, Change::Subtree);
      }
    }
    const bool complete = v.cache && replayChanges(v.root, v.cache->saved(), now, cancel, collect)
                          && !history.lost;
    if (cancel) return false;
    auto checkpoint = now;
    // The journal replay covers names only. A gap in the live size/time
    // notifications also requires checking the retained column values.
    if (complete && !(lostLive && table.tracksStats())) {
      if (startup) replayed += history.folders.size();
      changed = history.apply(table, cancel, unreadable);
    } else if (startup || lostLive) {
      // Volumes without a readable journal, trimmed histories and dropped
      // notifications need a real comparison, even if the root mtime is equal.
      if (startup) {
        verified = true;
        phase = Phase::Verifying;
      }
      changed = table.refresh(v.root.path, cancel, true, &unreadable);
      if (!now.available()) unreadable.clear();  // always verified at the next launch
    } else if (v.cache) {
      // Some volumes allow querying a journal but deny reading it. A periodic
      // save must neither start a full walk nor move past an unverified gap.
      checkpoint = v.cache->saved();
      unreadable = v.cache->retry();
    }
    if (cancel) return false;
    if (startup && complete) skipped += unreadable.size();
    if (v.cache) {
      const auto generation = table.generation();
      if (!v.cache->checkpoint(table, checkpoint, cancel, std::move(unreadable))) {
        cacheFailed = true;
        v.cache.reset();
      }
      changed |= table.generation() != generation;
      v.dirty = false;
    }
    return changed;
  }

  void build(Mode mode, const QString& storage, Method method) {
    // Let queries see every saved drive before a long verification walk on
    // the first one. The live listeners already cover the entire interval.
    std::vector<ChangePoint> points(volumes.size());
    if (mode != Mode::MemoryOnly) {
      phase = Phase::Loading;
      for (size_t i = 0; i < volumes.size() && !cancel; ++i) {
        auto& v = volumes[i];
        points[i] = changePoint(v.root);
        v.cache = std::make_unique<Cache>(storage, v.root, method, points[i]);
        if (!v.cache->valid()) {
          cacheFailed = true;
          v.cache.reset();
        } else if (mode == Mode::Reuse && v.cache->load(*indexes[i], cancel)) {
          v.loaded = true;
          skipped += v.cache->skipped();
          indexed += indexes[i]->counts().total();
          restored = true;
        }
      }
    }
    for (size_t i = 0; i < volumes.size() && !cancel; ++i) {
      auto& v = volumes[i];
      auto& table = *indexes[i];
      const auto& point = points[i];
      const auto others = indexed.load() - table.counts().total();
      Method actual;
      if (v.loaded) {
        actual = v.cache->method();
        synchronize(i, point, true);
      } else {
        if (cancel) return;
        phase = Phase::Scanning;
        scanned = true;
        const auto report = scan(v.root, method, workerCount(), cancel, [&](const Batch& batch) {
          if (cancel) return;
          table.append(batch);
          indexed += batch.size();
        }, [&] {
          table.reset();
          indexed = others;
        });
        if (cancel) return;
        actual = report.method;
        const auto counts = table.finish();
        skipped += report.skipped + counts.missing;
        if (report.error) {
          ++failures;
          v.cache.reset();
        } else if (v.cache) {
          phase = Phase::Saving;
          // This cursor precedes enumeration. Changes during a long scan are
          // covered by both the live watcher and the next journal replay.
          if (!v.cache->save(table, point, actual, report.skipped + counts.missing, cancel)) {
            cacheFailed = true;
            v.cache.reset();
          }
        }
      }
      if (actual == Method::Volume) volume = true;
      else directory = true;
      indexed = others + table.counts().total();
    }
    phase = Phase::Ready;
  }
};

FileSearchEngine::FileSearchEngine(QObject* parent, QString cacheDirectory)
    : QObject(parent), cacheDirectory_(std::move(cacheDirectory)) {
  scans_.setMaxThreadCount(1);
  queries_.setMaxThreadCount(1);
  metadata_.setMaxThreadCount(1);
  batch_.setSingleShot(true);
  connect(&batch_, &QTimer::timeout, this, &FileSearchEngine::fetchDetails);
  poll_.setInterval(400);
  connect(&poll_, &QTimer::timeout, this, &FileSearchEngine::tick);
  liveRefresh_.setSingleShot(true);
  liveRefresh_.setInterval(1000);
  connect(&liveRefresh_, &QTimer::timeout, this, [this] { runQuery(Request::Live); });
}

FileSearchEngine::~FileSearchEngine() {
  if (session_) session_->cancel = true;
  if (cancelQuery_) *cancelQuery_ = true;
  cancelDetails();
  monitors_.clear();
  scans_.waitForDone();
  queries_.waitForDone();
  metadata_.waitForDone();
}

void FileSearchEngine::stop() {
  poll_.stop();
  liveRefresh_.stop();
  if (session_) session_->cancel = true;
  if (cancelQuery_) *cancelQuery_ = true;
  queries_.clear();
  scans_.clear();
  monitors_.clear();
  session_.reset();
  cancelQuery_.reset();
  building_ = updating_ = refreshPending_ = reportedStale_ = false;
  buildTimeMs_ = 0;
  lastQuerySize_ = 0;
  publish({});
  emit statusChanged();
}

bool FileSearchEngine::clearIndex() {
#ifdef Q_OS_WIN
  std::vector<std::weak_ptr<Index>> views;
  if (session_) views.assign(session_->indexes.begin(), session_->indexes.end());
#endif
  stop();
#ifdef Q_OS_WIN
  // DeleteFile may report success while leaving a mapped file pending deletion.
  // Only an explicit clear drains cancelled work and releases queued views.
  scans_.waitForDone();
  queries_.waitForDone();
  for (const auto& view : views)
    if (auto table = view.lock()) table->reset();
#endif
  return Cache::clear(cacheDirectory_);
}

void FileSearchEngine::start(const QString& folder, bool preferVolume, Mode mode) {
  stop();
  timer_.start();
  auto s = session_ = std::make_shared<Session>();
  std::vector<Root> roots;
  if (folder.isEmpty()) roots = localRoots();
  else {
    const QFileInfo info(folder);
    const auto path = info.isDir() ? info.canonicalFilePath() : QString();
    if (!path.isEmpty()) roots.push_back({path.toUtf8().toStdString(), false});
  }
  if (roots.empty()) {
    ++s->failures;
    emit statusChanged();
    return;
  }
  if (!cacheDirectory_.isEmpty()) {
    const auto own = QDir(cacheDirectory_).absolutePath().toUtf8().toStdString();
    s->ignored.push_back(own);
#ifdef Q_OS_MACOS
    s->ignored.push_back(dataVolume + own);
#endif
  }
  s->pending.resize(roots.size());
  for (const auto& root : roots) s->volumes.push_back({root, nullptr});
  // Install all listeners before capturing any journal position or snapshot.
  for (size_t i = 0; i < roots.size(); ++i) {
    auto watcher = monitor(roots[i], [s, i](std::string dir, Change kind) {
      s->changed(i, std::move(dir), kind);
    });
    if (!watcher) s->stale = true;
    bool trackStats = false;
#ifdef Q_OS_WIN
    trackStats = roots[i].volume && watcher;
#endif
    s->indexes.push_back(std::make_shared<Index>(roots[i].path, trackStats));
    monitors_.push_back(std::move(watcher));
  }
  building_ = true;
  s->phase = mode == Mode::Reuse ? Phase::Loading : Phase::Scanning;
  poll_.start();
  emit statusChanged();
#ifdef Q_OS_MACOS
  const auto method = preferVolume ? Method::Automatic : Method::Directory;
#else
  Q_UNUSED(preferVolume)
  const auto method = Method::Automatic;
#endif
  scans_.start(new Task([this, s, mode, method, storage = cacheDirectory_] {
    s->build(mode, storage, method);
    if (s->cancel) return;
    QMetaObject::invokeMethod(this, [this, s] {
      if (session_ != s) return;
      buildTimeMs_ = timer_.elapsed();
      building_ = false;
      checkpointTimer_.start();
      emit statusChanged();
      runQuery();
      tick();
    }, Qt::QueuedConnection);
  }));
}

void FileSearchEngine::setActive(bool active) {
  if (active_ == active) return;
  active_ = active;
  if (!active) {
    cancelDetails();
    ++queryRevision_;
  }
  if (!active_ && cancelQuery_) {
    *cancelQuery_ = true;
    queries_.clear();
    cancelQuery_.reset();
    refreshPending_ = true;
  } else if (active_ && refreshPending_) {
    runQuery();
  }
}

void FileSearchEngine::find(const QString& text, Kind kind) {
  query_ = Query(text, kind);
  ++queryRevision_;
  runQuery(Request::Find);
}

void FileSearchEngine::sort(Column column, Qt::SortOrder order) {
  if (sort_.column == column && sort_.order == order) return;
  if (sort_.column != column || cancelQuery_) ++queryRevision_;
  sort_ = {column, order};
  runQuery(Request::Sort);
}

void FileSearchEngine::publish(std::shared_ptr<const Result> result) {
  cancelDetails();
  result_ = result ? std::move(result) : std::make_shared<Result>();
  emit resultsChanged();
}

void FileSearchEngine::cancelDetails() {
  cancelPendingDetails();
  details_.clear();
}

void FileSearchEngine::cancelPendingDetails() {
  batch_.stop();
  if (cancelDetails_) *cancelDetails_ = true;
  cancelDetails_.reset();
  metadata_.clear();
  requested_.clear();
}

const Details* FileSearchEngine::details(int row) {
  if (const auto* cached = details_.object(row)) return cached;
  if (!active_ || size_t(row) >= result_->count) return nullptr;
  if (!requested_.contains(row)) requested_.insert(row, result_->item(size_t(row)).path);
  if (!cancelDetails_ && !batch_.isActive()) batch_.start();
  return nullptr;
}

// Coalesce all cells requested by a paint pass. A new result set invalidates
// both the bounded cache and outstanding reads, even if the row numbers match.
void FileSearchEngine::fetchDetails() {
  if (requested_.isEmpty()) return;
  auto cancel = cancelDetails_ = std::make_shared<std::atomic_bool>(false);
  metadata_.start(new Task([this, cancel, requests = requested_] {
    QMap<int, Details> values;
    for (auto it = requests.cbegin(); it != requests.cend(); ++it) {
      if (*cancel) return;
      values.insert(it.key(), readDetails(it.value()));
    }
    QMetaObject::invokeMethod(this, [this, cancel, values] {
      if (*cancel) return;
      for (auto it = values.cbegin(); it != values.cend(); ++it) {
        requested_.remove(it.key());
        details_.insert(it.key(), new Details(it.value()));
      }
      cancelDetails_.reset();
      emit detailsChanged(values.firstKey(), values.lastKey());
      if (!requested_.isEmpty()) batch_.start();
    }, Qt::QueuedConnection);
  }));
}

void FileSearchEngine::runQuery(Request request) {
  if (!session_) return;
  // Only new user input supersedes a query. Continuous file activity should
  // never prevent the current search from producing a result.
  if (!active_ || ((request == Request::Refresh || request == Request::Live) && cancelQuery_)) {
    refreshPending_ = true;
    return;
  }
  // A header click on a settled result only needs a new permutation. Copy
  // its compact match IDs on the worker, keeping the visible view immutable.
  const auto matches = request == Request::Sort && !building_ && !updating_ &&
      !cancelQuery_ && !refreshPending_ && !liveRefresh_.isActive() ? result_ : nullptr;
  liveRefresh_.stop();
  backgroundRefresh_ = request == Request::Live;
  refreshPending_ = false;
  if (cancelQuery_) *cancelQuery_ = true;
  cancelQuery_.reset();
  queries_.clear();
  lastQuerySize_ = indexed();
  if (query_.empty() && building_ && !restored()) {
    publish({});
    return;
  }
  auto cancel = cancelQuery_ = std::make_shared<std::atomic_bool>(false);
  queries_.start(new Task([this, s = session_, cancel, q = query_, requested = sort_,
                           matches, revision = queryRevision_] {
    // A queued find may have been superseded by a header click or hidden
    // window before it ran. Invalidate on the worker that actually runs.
    if (revision != s->sortRevision) {
      s->sortCache = {};
      s->sortRevision = revision;
    }
    auto result = std::make_shared<Result>();
    if (matches) {
      result->ranks = matches->ranks;
      result->count = matches->count;
    } else {
      *result = search(s->indexes, q, *cancel);
    }
    if (*cancel) return;
    sortResults(*result, requested, *cancel, &s->sortCache, matches.get());
    if (cancel->load()) return;
    QMetaObject::invokeMethod(this, [this, cancel, result] {
      if (!cancel->load()) {
        cancelQuery_.reset();
        publish(result);
        if (refreshPending_) runQuery();
      }
    }, Qt::QueuedConnection);
  }));
  if (sorting()) emit statusChanged();
}

void FileSearchEngine::tick() {
  auto s = session_;
  if (!s) return;
  if (building_) {
    emit statusChanged();
    if (active_ && !cancelQuery_ && indexed() != lastQuerySize_ &&
        (restored() || !query_.empty())) runQuery();
    return;
  }
  if (s->stale && !reportedStale_) {
    reportedStale_ = true;
    emit statusChanged();
  }
  if (updating_) return;
  const bool checkpoint = s->needsSave && checkpointTimer_.elapsed() >= 10000;
  std::vector<Changes> changes(s->indexes.size());
  bool ready = checkpoint;
  {
    std::lock_guard<std::mutex> lock(s->mutex);
    for (const auto& c : s->pending) ready |= c.lost || !c.folders.empty();
    if (!ready) return;
    s->pending.swap(changes);
  }
  if (checkpoint) checkpointTimer_.restart();
  updating_ = true;
  scans_.start(new Task([this, s, changes = std::move(changes), checkpoint] {
    bool changed = false, statsChanged = false, dirty = false;
    uint64_t count = 0;
    for (size_t i = 0; i < changes.size(); ++i) {
      if (s->cancel) return;
      auto& v = s->volumes[i];
      auto& table = *s->indexes[i];
      const auto revision = table.statsRevision();
      std::vector<std::string> retry;
      if (changes[i].apply(table, s->cancel, retry)) {
        changed = true;
        if (v.cache) v.dirty = true;
      }
      if (!retry.empty() && v.cache) v.dirty = true;
      if (changes[i].lost || (checkpoint && v.dirty)) {
        changed |= s->synchronize(i, changePoint(v.root), false, changes[i].lost);
      }
      statsChanged |= revision != table.statsRevision();
      count += table.counts().total();
      dirty |= v.dirty;
    }
    s->needsSave = dirty;
    s->indexed = count;
    QMetaObject::invokeMethod(this, [this, s, changed, statsChanged] {
      if (s != session_) return;
      updating_ = false;
      if (changed || s->cacheFailed) emit statusChanged();
      const bool byStats = sort_.column == Column::Modified || sort_.column == Column::Size;
      if (!changed && !(statsChanged && byStats)) return;
      // System-drive log writes can arrive on every poll. Coalesce them
      // without restarting the timer; explicit clicks always run immediately.
      if (active_ && byStats && result_->count >= 65536) {
        if (!liveRefresh_.isActive()) liveRefresh_.start();
      } else {
        runQuery(Request::Live);
      }
    }, Qt::QueuedConnection);
  }));
}

FileSearchEngine::Phase FileSearchEngine::phase() const {
  return session_ ? session_->phase.load() : Phase::Idle;
}
bool FileSearchEngine::restored() const { return session_ && session_->restored.load(); }
bool FileSearchEngine::scanned() const { return session_ && session_->scanned.load(); }
bool FileSearchEngine::verifiedTree() const { return session_ && session_->verified.load(); }
bool FileSearchEngine::cacheFailed() const { return session_ && session_->cacheFailed.load(); }
uint64_t FileSearchEngine::replayedDirectories() const {
  return session_ ? session_->replayed.load() : 0;
}
bool FileSearchEngine::stale() const { return session_ && session_->stale.load(); }
uint64_t FileSearchEngine::indexed() const { return session_ ? session_->indexed.load() : 0; }
uint64_t FileSearchEngine::skipped() const { return session_ ? session_->skipped.load() : 0; }
int FileSearchEngine::failures() const { return session_ ? session_->failures.load() : 0; }
bool FileSearchEngine::usedVolume() const { return session_ && session_->volume.load(); }
bool FileSearchEngine::usedDirectory() const { return session_ && session_->directory.load(); }
