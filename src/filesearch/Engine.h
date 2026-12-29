#pragma once

#include "Cache.h"
#include "ResultSort.h"

#include <QCache>
#include <QMap>
#include <QObject>
#include <QElapsedTimer>
#include <QThreadPool>
#include <QTimer>

// The GUI owns the monitors, one background queue owns all mutations, and
// another runs the newest search. No scan or search waits on the GUI.
class FileSearchEngine final : public QObject {
  Q_OBJECT
 public:
  enum class Mode { Reuse, Rebuild, MemoryOnly };
  enum class Phase { Idle, Loading, Scanning, Saving, Updating, Verifying, Ready };
  explicit FileSearchEngine(QObject* parent = nullptr,
                            QString cacheDirectory = FileSearch::Cache::defaultDirectory());
  ~FileSearchEngine() override;

  void start(const QString& folder = {}, bool preferVolume = false, Mode mode = Mode::Reuse);
  void stop();
  bool clearIndex();
  qint64 cacheBytes() const { return FileSearch::Cache::diskBytes(cacheDirectory_); }
  void setActive(bool active);
  void find(const QString& text, FileSearch::Kind kind);
  void sort(FileSearch::Column column, Qt::SortOrder order);
  bool sorting() const {
    return cancelQuery_ && !backgroundRefresh_ && sort_.column != FileSearch::Column::Relevance;
  }
  const FileSearch::Details* details(int row);
  // A fast scrollbar jump abandons pending reads but can reuse cached rows.
  void cancelPendingDetails();
  bool isRunning() const { return session_ != nullptr; }
  bool building() const { return building_; }
  bool stale() const;
  uint64_t indexed() const;
  uint64_t skipped() const;
  int failures() const;
  bool usedVolume() const;
  bool usedDirectory() const;
  Phase phase() const;
  bool restored() const;
  bool scanned() const;
  bool verifiedTree() const;
  bool cacheFailed() const;
  uint64_t replayedDirectories() const;
  qint64 buildTimeMs() const { return building_ ? timer_.elapsed() : buildTimeMs_; }
  const FileSearch::Result& result() const { return *result_; }
  const FileSearch::Query& query() const { return query_; }

 signals:
  void statusChanged();
  void resultsChanged();
  void detailsChanged(int first, int last);

 private:
  struct Session;
  enum class Request { Refresh, Live, Find, Sort };
  void tick();
  void runQuery(Request request = Request::Refresh);
  void publish(std::shared_ptr<const FileSearch::Result> result);
  void fetchDetails();
  void cancelDetails();
  QTimer poll_, liveRefresh_;
  const QString cacheDirectory_;
  QElapsedTimer timer_;
  QElapsedTimer checkpointTimer_;
  QThreadPool scans_, queries_, metadata_;
  QTimer batch_;
  QCache<int, FileSearch::Details> details_{1024};
  QMap<int, std::string> requested_;
  std::shared_ptr<std::atomic_bool> cancelDetails_;
  std::shared_ptr<Session> session_;
  std::vector<std::unique_ptr<FileSearch::Monitor>> monitors_;
  std::shared_ptr<std::atomic_bool> cancelQuery_;
  FileSearch::Query query_{QString()};
  FileSearch::Sort sort_;
  std::shared_ptr<const FileSearch::Result> result_ = std::make_shared<FileSearch::Result>();
  uint64_t queryRevision_ = 0;
  bool building_ = false;
  bool updating_ = false;
  bool active_ = true;
  bool refreshPending_ = false;
  bool backgroundRefresh_ = false;
  bool reportedStale_ = false;
  qint64 buildTimeMs_ = 0;
  uint64_t lastQuerySize_ = 0;
};
