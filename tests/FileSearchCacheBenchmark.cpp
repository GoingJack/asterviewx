// Explicitly invoked on macOS. Each sample gets a fresh process. The parent
// owns the temporary private index and changes its fixture only between runs.
#include "filesearch/Engine.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>

#include <libproc.h>
#include <sys/resource.h>
#include <unistd.h>
#include <cstdio>

namespace {
struct Memory {
  double footprint, peak, rss, maxRss;
};

Memory memory() {
  rusage_info_v4 info{};
  proc_pid_rusage(getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&info));
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  return {info.ri_phys_footprint / 1048576., info.ri_lifetime_max_phys_footprint / 1048576.,
          info.ri_resident_size / 1048576., usage.ru_maxrss / 1048576.};
}

int sample(const QStringList& args) {
  const auto mode = args[2];
  const bool disk = args[3] != "fixture";
  const bool volume = args[3] == "searchfs";
  const bool persistent = mode != "memory";
  const bool warm = mode.startsWith("resume");
  const auto& storage = args[4];
  const auto& root = args[5];
  const auto& token = args[6];
  const auto& suffix = args[7];
  FileSearchEngine engine(nullptr, storage);
  QElapsedTimer elapsed;
  elapsed.start();
  engine.start(disk ? QString() : root, volume, persistent ? FileSearchEngine::Mode::Reuse
                                                         : FileSearchEngine::Mode::MemoryOnly);
  const auto until = [&](auto done, qint64 timeout) {
    const auto limit = elapsed.elapsed() + timeout;
    while (!done() && elapsed.elapsed() < limit) {
      QCoreApplication::processEvents();
      QThread::msleep(1);
    }
    return done();
  };
  if (!until([&] { return !engine.building(); }, 300000)) return 2;
  const auto ready = engine.buildTimeMs();
  const auto built = memory();
  engine.find(token, FileSearch::Kind::All);
  const auto correct = [&] {
    if (engine.result().count != 2) return false;
    QStringList paths;
    for (int i = 0; i < 2; ++i) paths << FileSearch::displayPath(engine.result().item(i).path);
    return paths.contains(root + "/" + token + "." + suffix) &&
           paths.contains(root + "/nested/" + token + "-" + suffix + ".txt");
  };
  const auto ok = until(correct, 8000);
  const auto found = elapsed.elapsed();
  const auto matched = memory();
  qint64 base = 0, patch = 0;
  for (const auto& file : QDir(storage).entryInfoList(QDir::Files)) {
    if (file.fileName().endsWith(".idx")) base += file.size();
    if (file.fileName().endsWith(".delta")) patch += file.size();
  }
  const bool success = ok && !engine.failures() && !engine.cacheFailed() &&
                        engine.restored() == warm && engine.scanned() != warm &&
                        !engine.verifiedTree() && engine.usedVolume() == volume &&
                        engine.usedDirectory() != volume;
  std::printf("%s,%lld,%lld,%llu,%llu,%d,%d,%d,%llu,%lld,%lld,%.1f,%.1f,%.1f,%.1f,%.1f,%d\n",
              qPrintable(mode), ready, found, engine.indexed(), engine.skipped(), engine.scanned(),
              engine.restored(), engine.verifiedTree(), engine.replayedDirectories(), base, patch,
              built.footprint, built.peak, built.rss, built.maxRss, matched.footprint, success);
  std::fflush(stdout);
  return success ? 0 : 3;
}

bool touch(const QString& name) {
  QFile file(name);
  return file.open(QIODevice::WriteOnly | QIODevice::NewOnly);
}
}  // namespace

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  const auto args = app.arguments();
  if (args.size() == 8 && args[1] == "--sample") return sample(args);
  if (args.size() != 2 || (args[1] != "disk" && args[1] != "fixture" && args[1] != "searchfs")) {
    std::fprintf(stderr, "Usage: %s disk | searchfs | fixture\n", argv[0]);
    return 1;
  }
  QTemporaryDir work;
  if (!work.isValid()) return 1;
  const auto storage = work.filePath("index");
  if (!QDir(work.path()).mkpath("source/nested")) return 1;
  const auto root = QFileInfo(work.filePath("source")).canonicalFilePath();
  const auto token = "avx-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
  auto original = [&](const QString& ext) { return root + "/" + token + "." + ext; };
  auto nested = [&](const QString& ext) { return root + "/nested/" + token + "-" + ext + ".txt"; };
  QString ext = "mov";
  if (!touch(original(ext)) || !touch(nested(ext))) return 1;
  std::puts("mode,ready_ms,matched_ms,indexed,skipped,scanned,restored,verified,replayed_dirs,"
            "base_bytes,delta_bytes,footprint_MiB,peak_footprint_MiB,rss_MiB,peak_rss_MiB,"
            "after_query_MiB,ok");
  std::fflush(stdout);
  const auto run = [&](const QString& mode) {
    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    child.start(app.applicationFilePath(), {"--sample", mode, args[1], storage, root, token, ext});
    if (!child.waitForFinished(330000)) {
      child.kill();
      child.waitForFinished();
      return false;
    }
    return child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0;
  };
  if (!run("memory") || !run("initial")) return 2;
  for (auto next : {"mp4", "png", "mkv"}) {
    if (!QFile::rename(original(ext), original(next)) ||
        !QFile::remove(nested(ext)) || !touch(nested(next))) return 1;
    ext = next;
    if (!run("resume-" + ext)) return 3;
  }
  if (!run("resume-unchanged")) return 4;
  return 0;
}
