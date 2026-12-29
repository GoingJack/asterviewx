#pragma once

#include "Index.h"

#include <QRegularExpression>
#include <QStringList>

#include <array>

namespace FileSearch {

struct Query {
  explicit Query(const QString& text, Kind filter = Kind::All);
  struct Term {
    std::string bytes;
    uint32_t mask = 0;
    QString text, parentSuffix, namePrefix;
    QRegularExpression glob;
    bool wildcard = false;
    bool exclude = false;
    bool path = false;
    bool suffix = false;
    bool component = false;
  };
  Kind filter;
  std::vector<Term> terms;
  QStringList extensions;
  std::vector<std::string> extensionBytes;
  QStringList highlights;
  uint32_t mask = 0;
  bool empty() const { return terms.empty() && extensions.isEmpty() && filter == Kind::All; }
};

using Catalogs = std::vector<std::shared_ptr<Index>>;

// Keep only row numbers for all matches. Materialize paths on demand for the
// visible rows. Index instances outlive rows even during a scope change.
struct Result {
  struct Key {
    const Index* catalog = nullptr;
    uint32_t generation = 0;
    uint32_t id = 0;
  };
  struct Group {
    std::shared_ptr<Index> catalog;
    uint32_t generation = 0;
    IndexBuffer<uint32_t> rows;
    // An empty query returns long runs of consecutive IDs. Keep the
    // discontinuities only, instead of copying millions of row numbers.
    struct Run { uint32_t offset, first; };
    std::vector<Run> runs;
    uint32_t length = 0;
    size_t size() const { return runs.empty() ? rows.size() : length; }
    uint32_t idAt(size_t row) const;
  };
  std::array<std::vector<Group>, 3> ranks;
  // Empty in relevance order. An explicit sort only permutes result offsets,
  // keeping the compact ID runs and original index generations intact.
  IndexBuffer<size_t> order;
  // A large numeric sort already produces 32-bit offsets. Keep that buffer
  // directly instead of widening and copying millions of them for the view.
  IndexBuffer<uint32_t> compactOrder;
  size_t count = 0;
  Key key(size_t row) const;
  size_t position(Key key) const;
  Item item(size_t row, PathPart part = PathPart::Full) const;
};

Result search(const Catalogs& catalogs, const Query& query, const std::atomic_bool& cancel);
QString displayPath(const std::string& path);
}  // namespace FileSearch
