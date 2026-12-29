#include "Query.h"

#include <QDir>
#include <QFile>

#include <algorithm>

namespace FileSearch {
namespace {
QStringList tokenize(const QString& input) {
  bool quote = false;
  QString token;
  QStringList tokens;
  for (QChar c : input) {
    if (c == '"') quote = !quote;
    else if (!quote && c.isSpace()) {
      if (!token.isEmpty()) tokens << token;
      token.clear();
    } else token += c;
  }
  if (!token.isEmpty()) tokens << token;
  return tokens;
}

size_t asciiFind(std::string_view name, std::string_view term) {
  if (term.empty()) return 0;
  if (name.size() < term.size()) return name.npos;
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
  const auto end = name.size() - term.size();
  for (size_t i = 0; i <= end; ++i) {
    if (lower(name[i]) != term[0]) continue;
    size_t j = 1;
    while (j < term.size() && lower(name[i + j]) == term[j]) ++j;
    if (j == term.size()) return i;
  }
  return name.npos;
}

#ifdef Q_OS_MACOS
const auto dataMount = QString::fromLatin1(dataVolume);
const QStringList& firmlinks() {
  static const auto paths = [] {
    QStringList result;
    QFile file(QStringLiteral("/usr/share/firmlinks"));
    if (file.open(QIODevice::ReadOnly)) {
      while (!file.atEnd()) {
        const auto columns = file.readLine().trimmed().split('\t');
        if (columns.size() == 2 && columns[0] == "/" + columns[1])
          result << QString::fromUtf8(columns[0]);
      }
    }
    return result;
  }();
  return paths;
}
#endif
}  // namespace

QString displayPath(const std::string& bytes) {
  const auto path = QString::fromUtf8(bytes.data(), int(bytes.size()));
#ifdef Q_OS_MACOS
  if (path.startsWith(dataMount + '/')) {
    const auto visible = path.mid(dataMount.size());
    for (const auto& link : firmlinks())
      if (visible == link || visible.startsWith(link + '/')) return visible;
  }
#endif
  return path;
}

Query::Query(const QString& text, Kind type) : filter(type) {
  for (auto token : tokenize(text)) {
    Term term;
    term.exclude = token.size() > 1 && token.startsWith('-');
    if (term.exclude) token.remove(0, 1);
    if (!term.exclude && token.startsWith("ext:", Qt::CaseInsensitive) && token.size() > 4) {
      for (auto ext : token.mid(4).replace(',', ';').split(';')) {
        if (ext.startsWith('.')) ext.remove(0, 1);
        if (!ext.isEmpty()) {
          extensions << ext;
          extensionBytes.push_back(ext.toCaseFolded().toUtf8().toStdString());
        }
      }
      continue;
    }
    if (token.startsWith("path:", Qt::CaseInsensitive) && token.size() > 5) {
      term.path = true;
      token.remove(0, 5);
    }
    if (token.contains('/') || token.contains('\\')) term.path = true;
    if (term.path) token.replace('\\', '/');
    term.text = token.normalized(QString::NormalizationForm_C).toCaseFolded();
    term.bytes = term.text.toUtf8().toStdString();
    term.wildcard = token.contains('*') || token.contains('?');
    term.component = term.path && !term.wildcard && !token.contains('/');
    if (term.path && !term.wildcard && !term.component) {
      const auto slash = term.text.lastIndexOf('/');
      term.parentSuffix = term.text.left(slash + 1);
      term.namePrefix = term.text.mid(slash + 1);
    }
    term.mask = nameMask(term.bytes);
    if (term.wildcard) {
      term.suffix = term.bytes[0] == '*' && term.bytes.find_first_of("*?", 1) == term.bytes.npos;
      auto literal = term.text;
      literal.remove('*').remove('?');
      term.mask = nameMask(literal.toUtf8().toStdString());
      auto expr = QRegularExpression::escape(term.text);
      expr.replace("\\*", ".*").replace("\\?", ".");
      term.glob = QRegularExpression("\\A" + expr + "\\z",
                                    QRegularExpression::DotMatchesEverythingOption);
    } else if (!term.exclude && !term.path) {
      highlights << token;
    }
    if (!term.path && !term.exclude) mask |= term.mask;
    terms.push_back(std::move(term));
  }
  // Evaluate the cheapest predicates first. Full paths need parent lookups.
  std::stable_sort(terms.begin(), terms.end(), [](const Term& a, const Term& b) {
    return 2 * a.path + a.wildcard < 2 * b.path + b.wildcard;
  });
}

void Index::search(const Query& query, Result& result, const std::atomic_bool& cancel) const {
  size_t limit;
  uint32_t generation;
  bool useRuns;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    limit = size_;
    generation = generation_;
    for (auto& rank : result.ranks) rank.back().generation = generation;
    useRuns = !building_ && query.empty();
    if (useRuns && counts_.total() == limit - 1) {
      auto& all = result.ranks.back().back();
      all.runs.push_back({0, 1});
      all.length = uint32_t(limit - 1);
      result.count += all.length;
      return;
    }
  }
  // For path:Downloads, compare each component directly. Files in the same
  // directory share an answer for their ancestors, even with Unicode names.
  struct Ancestors {
    Id parent = UINT32_MAX;
    bool matches = false, root = false, matchName = false;
  };
  std::vector<Ancestors> ancestors(query.terms.size());
  for (size_t i = 0; i < query.terms.size(); ++i) {
    const auto& term = query.terms[i];
    if (term.component)
      ancestors[i].root = displayPath(root_).normalized(QString::NormalizationForm_C)
                              .toCaseFolded().contains(term.text);
  }
  const auto contains = [&](Id id, const Query::Term& term) {
    const auto& entry = at(id);
    if (!(entry.flags & Unicode))
      return (entry.mask & term.mask) == term.mask && asciiFind(name(id), term.bytes) != term.bytes.npos;
    return QString::fromUtf8(name(id).data(), entry.length).normalized(QString::NormalizationForm_C)
        .toCaseFolded().contains(term.text);
  };
  for (size_t start = 0; start < limit; start += blockSize) {
    if (cancel.load()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    // A failed native volume scan may have reset this catalog.
    if (generation != generation_) return;
    const auto& block = blocks_[start / blockSize];
    const size_t end = std::min<size_t>(limit - start, blockSize);
    for (size_t j = start ? 0 : 1; j < end; ++j) {
      const auto& e = block.rows()[j];
      if (e.kind == Kind::All || (query.filter != Kind::All && e.kind != query.filter)) continue;
      if ((e.mask & query.mask) != query.mask && !(e.flags & Unicode)) continue;
      const Id id = Id(start + j);
      if (useRuns) {
        auto& all = result.ranks.back().back();
        if (all.runs.empty() || all.runs.back().first + (all.length - all.runs.back().offset) != id)
          all.runs.push_back({all.length, id});
        ++all.length;
        ++result.count;
        continue;
      }
      const std::string_view text(block.text() + e.offset, e.length);
      if (!query.extensions.isEmpty()) {
        const size_t dot = text.rfind('.');
        if (e.kind == Kind::Folder || dot == text.npos) continue;
        const auto ext = text.substr(dot + 1);
        if (e.flags & Unicode) {
          if (!query.extensions.contains(QString::fromUtf8(ext.data(), int(ext.size())),
                                         Qt::CaseInsensitive)) continue;
        } else if (std::none_of(query.extensionBytes.begin(), query.extensionBytes.end(),
                   [ext](const auto& x) { return ext.size() == x.size() && !asciiFind(ext, x); })) {
          continue;
        }
      }
      int rank = 2;
      bool accepted = true;
      QString folded, path;
      for (size_t k = 0; k < query.terms.size(); ++k) {
        const auto& term = query.terms[k];
        int pos = -1;
        bool exact = false;
        bool useParent = term.path && !term.wildcard;
#ifdef Q_OS_MACOS
        if (!e.parent && root_ == dataVolume) useParent = false;
#endif
        if (useParent && term.component) {
          auto& a = ancestors[k];
          if (a.parent != e.parent) {
            a.parent = e.parent;
            a.matches = a.root;
#ifdef Q_OS_MACOS
            // Firmlinked paths omit the Data mount in the visible namespace.
            if (a.root && root_ == dataVolume)
              a.matches = displayPath(absolute(e.parent)).contains(term.text, Qt::CaseInsensitive);
#endif
            for (Id p = e.parent; p && !a.matches; p = at(p).parent)
              a.matches = contains(p, term);
          }
          pos = (a.matches || contains(id, term)) ? 0 : -1;
        } else if (useParent) {
          // A literal containing '/' can match either entirely in the
          // parent path, or across its final separator and the basename.
          auto& a = ancestors[k];
          if (a.parent != e.parent) {
            a.parent = e.parent;
            auto prefix = displayPath(absolute(e.parent))
                              .normalized(QString::NormalizationForm_C).toCaseFolded();
            if (!prefix.endsWith('/')) prefix += '/';
            a.matches = prefix.contains(term.text);
            a.matchName = prefix.endsWith(term.parentSuffix);
          }
          if (a.matches) pos = 0;
          else if (a.matchName) {
            if (folded.isNull())
              folded = QString::fromUtf8(text.data(), e.length)
                           .normalized(QString::NormalizationForm_C).toCaseFolded();
            if (folded.startsWith(term.namePrefix)) pos = 0;
          }
        } else if (!term.path && term.suffix && !(e.flags & Unicode)) {
          const auto suffix = std::string_view(term.bytes).substr(1);
          if (text.size() >= suffix.size() &&
              !asciiFind(text.substr(text.size() - suffix.size()), suffix)) pos = 0;
        } else if (!term.path && !term.wildcard && !(e.flags & Unicode)) {
          const auto offset = asciiFind(text, term.bytes);
          if (offset != text.npos) pos = int(offset);
          exact = pos == 0 && text.size() == term.bytes.size();
        } else {
          auto& source = term.path ? path : folded;
          if (source.isNull()) {
            source = term.path ? displayPath(absolute(id))
                               : QString::fromUtf8(text.data(), int(text.size()));
            source = source.normalized(QString::NormalizationForm_C).toCaseFolded();
          }
          pos = term.wildcard ? (term.glob.match(source).hasMatch() ? 0 : -1)
                              : int(source.indexOf(term.text));
          exact = pos == 0 && source.size() == term.text.size();
        }
        if ((pos >= 0) == term.exclude) { accepted = false; break; }
        if (!term.path && !term.exclude && !pos) rank = std::min(rank, exact ? 0 : 1);
      }
      if (!accepted) continue;
      if (building_) {
        // Out-of-order directory batches can leave a temporary gap in the
        // ancestor chain. These matches will be picked up on the next pass.
        Id p = e.parent;
        while (p && at(p).kind != Kind::All) p = at(p).parent;
        if (p) continue;
      }
      result.ranks[rank].back().rows.push_back(id);
      ++result.count;
    }
  }
}

Result search(const Catalogs& catalogs, const Query& query, const std::atomic_bool& cancel) {
  Result result;
  for (const auto& catalog : catalogs) {
    if (cancel.load()) break;
    for (auto& rank : result.ranks) rank.push_back({catalog, 0, {}, {}, 0});
    catalog->search(query, result, cancel);
  }
  return result;
}

uint32_t Result::Group::idAt(size_t row) const {
  if (runs.empty()) return rows[row];
  auto it = std::upper_bound(runs.begin(), runs.end(), row,
                            [](size_t i, const Run& r) { return i < r.offset; });
  --it;
  return it->first + uint32_t(row - it->offset);
}

Result::Key Result::key(size_t row) const {
  if (row >= count) return {};
  if (!compactOrder.empty()) row = compactOrder[row];
  else if (!order.empty()) row = order[row];
  for (const auto& rank : ranks) {
    for (const auto& group : rank) {
      if (row < group.size()) return {group.catalog.get(), group.generation, group.idAt(row)};
      row -= group.size();
    }
  }
  return {};
}

size_t Result::position(Key key) const {
  size_t offset = 0;
  for (const auto& rank : ranks) {
    for (const auto& group : rank) {
      if (group.catalog.get() == key.catalog && group.generation == key.generation) {
        size_t lo = 0, hi = group.size();
        while (lo < hi) {
          const auto mid = lo + (hi - lo) / 2;
          if (group.idAt(mid) < key.id) lo = mid + 1;
          else hi = mid;
        }
        if (lo < group.size() && group.idAt(lo) == key.id) {
          const auto original = offset + lo;
          if (!compactOrder.empty())
            return size_t(std::find(compactOrder.begin(), compactOrder.end(), original) -
                          compactOrder.begin());
          if (order.empty()) return original;
          return size_t(std::find(order.begin(), order.end(), original) - order.begin());
        }
      }
      offset += group.size();
    }
  }
  return count;
}

Item Result::item(size_t row, PathPart part) const {
  const auto k = key(row);
  return k.catalog ? k.catalog->item(k.id, k.generation, part) : Item{};
}
}  // namespace FileSearch
