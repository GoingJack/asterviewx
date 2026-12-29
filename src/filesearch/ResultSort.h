#pragma once

#include "Query.h"

#include <limits>

namespace FileSearch {

enum class Column {
  Relevance = -1, Name, Location, Size, Extension, Type, Modified, Created, Accessed, Attributes, Count
};

struct Sort {
  Column column = Column::Relevance;
  Qt::SortOrder order = Qt::AscendingOrder;
};

struct Details {
  static constexpr qint64 unknown = (std::numeric_limits<qint64>::min)();
  qint64 bytes = unknown, modified = unknown, created = unknown, accessed = unknown;
  QString attributes;
  qint64 value(Column column) const;
};

// Only the query worker uses this snapshot. Live name changes append IDs
// within a catalog generation. A new user query or sort discards the keys.
struct SortCache {
  struct Catalog {
    uint32_t generation = 0;
    IndexBuffer<qint64> values;
  };
  Column column = Column::Relevance;
  std::unordered_map<const Index*, Catalog> catalogs;
};

// Reads directory-entry metadata only. Call from a worker, never a delegate.
Details readDetails(const std::string& path);
QString typeName(Kind kind);
void sortResults(Result& result, Sort sort, const std::atomic_bool& cancel,
                 SortCache* cache = nullptr);

}  // namespace FileSearch
