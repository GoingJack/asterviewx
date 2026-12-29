#pragma once

#include "Changes.h"
#include "Index.h"

#include <QByteArray>
#include <QString>

namespace FileSearch {
// Single writer on the scan queue. A snapshot is immutable on disk. A small,
// atomically replaced sidecar stores links changed in the snapshot, appended
// rows and the last journal position covered by those exact rows.
class Cache {
 public:
  static QString defaultDirectory();
  static bool clear(const QString& directory);
  static qint64 diskBytes(const QString& directory);

  Cache(const QString& directory, const Root& root, Method requested, const ChangePoint& current);
  bool load(Index& index, const std::atomic_bool& cancel);
  bool save(Index& index, const ChangePoint& point, Method method, uint64_t skipped,
            const std::atomic_bool& cancel);
  bool checkpoint(Index& index, const ChangePoint& point, const std::atomic_bool& cancel,
                  std::vector<std::string> retry = {});
  const std::vector<std::string>& retry() const { return retry_; }
  const ChangePoint& saved() const { return saved_; }
  Method method() const { return method_; }
  uint64_t skipped() const { return skipped_; }
  bool valid() const { return !prefix_.isEmpty(); }
  bool exists() const;

 private:
  bool restore(Index& index, const std::atomic_bool& cancel, bool justWritten);
  bool mapStats(Index& index, const std::atomic_bool& cancel);
  void saveStats(Index& index, const std::atomic_bool& cancel);
  bool validate(Index& index, const std::atomic_bool& cancel) const;
  void retirePrevious() const;
  QString prefix_, path_;
  uint64_t revision_ = 0;
  QByteArray key_, generation_;
  ChangePoint saved_;
  std::vector<std::string> retry_;
  Method method_ = Method::Directory;
  uint64_t skipped_ = 0;
  bool cacheStats_ = false;
};
}  // namespace FileSearch
