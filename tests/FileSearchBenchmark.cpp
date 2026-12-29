// Explicitly invoked macOS benchmark. One method per process so peak RSS is
// independent. Never save the catalog or print any filenames.
#include "filesearch/Index.h"
#include "filesearch/Query.h"

#include <libproc.h>
#include <mach/mach.h>
#include <sys/resource.h>
#include <unistd.h>

#include <chrono>
#include <charconv>
#include <cstdio>
#include <cstring>

using namespace FileSearch;

static void memory() {
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  mach_task_basic_info_data_t task{};
  mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
  task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&task), &count);
  std::printf(" rss=%.1f peak=%.1f MiB", task.resident_size / 1048576., usage.ru_maxrss / 1048576.);
  rusage_info_v4 info{};
  if (!proc_pid_rusage(getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&info)))
    std::printf(" footprint=%.1f peakFootprint=%.1f MiB", info.ri_phys_footprint / 1048576.,
                info.ri_lifetime_max_phys_footprint / 1048576.);
}

int main(int argc, char** argv) {
  if ((argc != 2 && argc != 3) ||
      (std::strcmp(argv[1], "bulk") && (argc != 2 || std::strcmp(argv[1], "searchfs")))) {
    std::fprintf(stderr, "Usage: %s searchfs | bulk [threads]\n", argv[0]);
    return 2;
  }
  const auto method = !std::strcmp(argv[1], "bulk") ? Method::Directory : Method::Volume;
  unsigned workers = method == Method::Directory ? workerCount() : 1;
  if (argc == 3) {
    const auto end = argv[2] + std::strlen(argv[2]);
    const auto parsed = std::from_chars(argv[2], end, workers);
    if (parsed.ec != std::errc() || parsed.ptr != end || !workers || workers > 32) {
      std::fprintf(stderr, "Expected a thread count from 1 to 32.\n");
      return 2;
    }
  }
  using Clock = std::chrono::steady_clock;
  std::atomic_bool cancel{false};
  Catalogs catalogs;
  std::printf("method=%s workers=%u", argv[1], workers);
  memory();
  std::puts("");
  std::fflush(stdout);
  auto elapsed = [](Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
  };
  uint64_t total = 0;
  const auto start = Clock::now();
  for (const auto& root : localRoots()) {
    const auto since = Clock::now();
    catalogs.emplace_back(std::make_shared<Index>(root.path));
    auto& table = *catalogs.back();
    const auto report = scan(root, method, workers, cancel,
        [&](const Batch& b) { table.append(b); }, [&] { table.reset(); });
    const auto counts = table.finish();
    total += counts.total();
    std::printf("mount=%s seconds=%.3f files=%llu folders=%llu skipped=%llu orphans=%llu error=%d",
                root.path.c_str(), elapsed(since), counts.files, counts.folders, report.skipped,
                counts.missing, report.error);
    memory();
    std::puts("");
    std::fflush(stdout);
    if (report.error) return 1;
  }
  std::printf("total=%llu seconds=%.3f", total, elapsed(start));
  memory();
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  const auto cpu = [](timeval t) { return t.tv_sec + t.tv_usec / 1000000.; };
  std::printf(" cpuUser=%.3f cpuSystem=%.3f\n", cpu(usage.ru_utime), cpu(usage.ru_stime));
  for (auto sample : {"asterviewx", ".png", "2026", "截图", "asterviewx", "*.mov",
                      "ext:png;jpg", "path:Downloads", "path:Downloads *.mp4"}) {
    Query query(QString::fromUtf8(sample));
    const auto since = Clock::now();
    const auto hits = search(catalogs, query, cancel);
    std::printf("query=%s count=%zu ms=%.2f\n", sample, hits.count, 1000 * elapsed(since));
  }
}
