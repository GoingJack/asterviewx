#include "Scanner.h"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace FileSearch {
void visitDirectories(Directory root, unsigned workers, const std::atomic_bool& cancel,
                      const Visitor& visit) {
  std::mutex mutex;
  std::condition_variable ready;
  std::vector<Directory> queue;
  queue.push_back(std::move(root));
  unsigned active = 0;
  auto run = [&](unsigned worker) {
    std::vector<Directory> children;
    for (;;) {
      Directory current;
      {
        std::unique_lock<std::mutex> lock(mutex);
        ready.wait(lock, [&] { return !queue.empty() || !active || cancel.load(); });
        if (queue.empty() || cancel.load()) break;
        current = std::move(queue.back());
        queue.pop_back();
        ++active;
      }
      children.clear();
      visit(worker, current, children);
      {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& dir : children) queue.emplace_back(std::move(dir));
        --active;
        if (!active || !children.empty() || cancel.load()) ready.notify_all();
      }
    }
  };

  if (workers <= 1) return run(0);
  std::vector<std::thread> pool;
  pool.reserve(workers - 1);
  for (unsigned i = 1; i < workers; ++i) {
    try {
      pool.emplace_back(run, i);
    } catch (const std::system_error&) {
      // Thread quotas can be lower than the CPU count. The caller also walks.
      break;
    }
  }
  run(0);
  for (auto& t : pool) t.join();
}

namespace {
ScanReport walk(const std::string& path, unsigned workers, const std::atomic_bool& cancel,
                const Receiver& receive) {
  struct State {
    Batch entries, buffer;
    ScanReport report;
  };
  std::vector<State> states(workers);
  std::atomic<uint64_t> next{1};
  visitDirectories({path, 0}, workers, cancel, [&](unsigned worker, Directory& current,
                                                   std::vector<Directory>& children) {
    auto& [entries, buffer, report] = states[worker];
    entries.clear();
    if (const int error = listDirectory(current.path, entries, cancel)) {
      ++report.skipped;
      if (!current.id) report.error = error;
    }
    if (!current.path.empty() && current.path.back() != '/') current.path += '/';
    for (auto& item : entries) {
      item.parent = current.id;
      if (item.directory) {
        item.directory = next.fetch_add(1, std::memory_order_relaxed);
        if (item.descend) children.push_back({current.path + item.name, item.directory});
      }
      buffer.emplace_back(std::move(item));
      if (buffer.size() >= 1024) {
        receive(buffer);
        buffer.clear();
      }
    }
  });
  ScanReport report;
  for (const auto& state : states) {
    if (!cancel && !state.buffer.empty()) receive(state.buffer);
    report.skipped += state.report.skipped;
    if (state.report.error) report.error = state.report.error;
  }
  return report;
}
}  // namespace

unsigned workerCount() {
  return std::clamp(std::thread::hardware_concurrency(), 2u, 8u);
}

ScanReport scan(const Root& root, Method method, unsigned workers,
                const std::atomic_bool& cancel, const Receiver& receive,
                const std::function<void()>& reset) {
  if (root.volume && method != Method::Directory) {
    auto report = scanVolume(root.path, cancel, receive);
    if (!report.error || cancel.load() || method == Method::Volume) return report;
    reset();
  }
  return walk(root.path, std::clamp(workers, 1u, 32u), cancel, receive);
}
}  // namespace FileSearch
