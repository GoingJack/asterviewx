#pragma once

#include "Query.h"

namespace FileSearch {

enum class Column {
  Relevance = -1, Name, Location, Size, Extension, Type, Modified, Created, Accessed, Attributes, Count
};

struct Sort {
  Column column = Column::Relevance;
  Qt::SortOrder order = Qt::AscendingOrder;
};

struct Details {
  static constexpr qint64 unknown = FileStats::unknown;
  qint64 bytes = unknown, modified = unknown, created = unknown, accessed = unknown;
  QString attributes;
  qint64 value(Column column) const;
};

// One column on the serial query queue. Keep the previous match IDs (or
// compact runs) in relevance order so a narrow search on a large drive
// costs one key per match, independent of the largest ID.
struct SortCache {
  struct Watch;
  struct Catalog {
    Result::Group matches;
    std::shared_ptr<Watch> watch;
  };
  Sort sort;
  std::vector<Catalog> catalogs;
  IndexBuffer<qint64> values;

  static size_t indexedKeys(const Result::Group& group, Column column, qint64* values,
                            const std::atomic_bool& cancel);
};

// Reads directory-entry metadata only. Call from a worker, never a delegate.
Details readDetails(const std::string& path);
QString typeName(Kind kind);
// Pass previous only when reordering the same published matches and cache.
void sortResults(Result& result, Sort sort, const std::atomic_bool& cancel,
                 SortCache* cache = nullptr, const Result* previous = nullptr);

}  // namespace FileSearch
