#include "ScrollAlignment.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace scroll {
namespace {
constexpr int gutterWidth = 80;

// A lane covers part of a line, so a blinking caret, changing scrollbar or
// floating button cannot invalidate a whole row. Ignore the unused alpha byte.
quint32 fingerprint(const QImage& image, int y, int left, int width, quint32 mask) {
  const auto* a = line(image, y);
  const auto* b = line(image, y + 2);
  quint32 hash = 2166136261u;
  for (int i = 0; i < 12; ++i) {
    const int x = left + ((2 * i + 1) * width) / 24;
    hash = (hash ^ (a[x] & mask)) * 16777619u;
    hash = (hash ^ (b[x] & mask)) * 16777619u;
  }
  return hash ^ (hash >> 16);
}

struct Anchor {
  quint32 hash = 0;
  int oldY = -1, newY = -1;
};

// Only unique matches get a vote. Repeated table rules, blank space and
// periodic patterns must not make the document longer on their own.
Alignment vote(const QImage& before, const QImage& after, quint32 mask) {
  const int h = after.height(), w = after.width();
  const int lanes = std::clamp(w / 64, 2, 8);
  const int margin = w / 50;
  const int overlap = std::max(32, h / 5);
  int capacity = 256;
  while (capacity < 4 * h) capacity *= 2;
  std::vector<Anchor> index(capacity);
  std::vector<int> counts(2 * h);
  std::vector<std::pair<int, int>> matches;
  int stationary = 0;
  matches.reserve(lanes * h);
  // A wide spreadsheet may have identical values in every column except
  // the row numbers. Sample that narrow gutter at a higher density.
  for (int lane = w >= 512 ? -1 : 0; lane < lanes; ++lane) {
    std::fill(index.begin(), index.end(), Anchor{});
    const int left = lane < 0 ? 2 : margin + (w - margin * 2) * lane / lanes;
    const int width = lane < 0 ? gutterWidth : margin + (w - margin * 2) * (lane + 1) / lanes - left;
    for (int y = 0; y + 2 < h; ++y) {
      const auto hash = fingerprint(before, y, left, width, mask);
      auto& entry = index[hash & (capacity - 1)];
      entry.hash = hash;
      entry.oldY = entry.oldY == -1 ? y : -2;
    }
    for (int y = 0; y + 2 < h; ++y) {
      const auto hash = fingerprint(after, y, left, width, mask);
      auto& entry = index[hash & (capacity - 1)];
      if (entry.oldY < 0 || entry.hash != hash) continue;
      entry.newY = entry.newY == -1 ? y : -2;
    }
    for (const auto& entry : index) {
      if (entry.newY < 0) continue;
      const int dy = entry.oldY - entry.newY;
      if (dy == 0) {
        ++stationary;
        continue;
      }
      if (std::abs(dy) > h - overlap) continue;
      ++counts[dy + h];
      matches.emplace_back(dy, entry.newY + 1);
    }
  }
  auto best = std::max_element(counts.begin(), counts.end());
  const int score = *best;
  if (score < 5) return {};
  const int shift = int(best - counts.begin()) - h;
  *best = 0;
  if (*std::max_element(counts.begin(), counts.end()) * 2 >= score) return {};

  // Join well inside the moving content, never at a fixed header or footer.
  // Keep the seam nearer the growing edge to reduce the size of each write.
  std::vector<int> rows;
  rows.reserve(score);
  for (const auto& match : matches)
    if (match.first == shift) rows.push_back(match.second);
  const auto range = std::minmax_element(rows.begin(), rows.end());
  if (*range.second - *range.first < 5) return {};
  // A small animated widget can contain more texture than an entire page.
  // Require support across the viewport if most landmarks are stationary.
  if (stationary > score && *range.second - *range.first < h / 4) return {};
  auto cut = rows.begin() + (shift > 0 ? score * 3 / 4 : score / 4);
  std::nth_element(rows.begin(), cut, rows.end());
  Alignment bestMatch;
  bestMatch.dy = shift;
  bestMatch.seam = *cut;
  return bestMatch;
}

bool similar(QRgb a, QRgb b) {
  return std::abs(qRed(a) - qRed(b)) <= 10 && std::abs(qGreen(a) - qGreen(b)) <= 10 &&
         std::abs(qBlue(a) - qBlue(b)) <= 10;
}

bool hasEdge(const QRgb* a, const QRgb* b) {
  return std::abs(qGreen(a[0]) - qGreen(a[1])) >= 42 ||
         std::abs(qGreen(b[0]) - qGreen(b[1])) >= 42;
}

}  // namespace

// A blinking caret, hover effect or fading scrollbar should neither grow
// the document nor interrupt automatic scrolling. Keep the old reference.
bool localChange(const QImage& before, const QImage& after) {
  const int w = after.width(), h = after.height();
  const int stepX = std::max(1, w / 240), stepY = std::max(1, h / 300);
  int first = h, left = w, right = 0;
  for (int y = 0; y < h; y += stepY) {
    const auto* old = line(before, y);
    const auto* now = line(after, y);
    for (int x = 2 + y % stepX; x < w - w / 50; x += stepX) {
      if (similar(old[x], now[x])) continue;
      first = std::min(first, y);
      left = std::min(left, x);
      right = std::max(right, x);
      if (y - first > h / 4 || (right - left > w / 2 && y - first > h / 12)) return false;
    }
  }
  return true;
}

namespace {
struct Evidence {
  int hits = 0, misses = 0;
  int first = 0, last = -1;
  unsigned int bands = 0;

  void record(bool ok, int y, int start, int height) {
    if (ok) {
      if (!hits) first = y;
      last = y;
      ++hits;
    } else {
      ++misses;
      bands |= 1u << (8 * (y - start) / height);
    }
  }

  bool conflicting() const {
    int spread = 0;
    for (auto n = bands; n; n &= n - 1) ++spread;
    return spread >= 6 && misses >= 14 && misses * 3 >= hits;
  }
};

struct Region {
  int left = 0, right = -1;
  int first = 0, last = 0;
  void include(int x, int y) {
    if (right < 0) {
      left = right = x;
      first = y;
    }
    left = std::min(left, x);
    right = std::max(right, x);
    last = y;
  }
};

// An animated button can obscure both its incoming and outgoing location.
// Only exempt a compact patch. Disagreement down an entire column (including
// just the row numbers of a spreadsheet) must still veto the alignment.
bool isolatedConflict(const Region& region, const std::vector<int>& rows, int step, int w, int h,
                      int overlap) {
  if (region.right < 0 || region.right - region.left > w / 4) return false;
  const int span = std::min(h / 5, overlap / 2);
  if (region.last - region.first < span) return true;
  if (step < span || step >= overlap) return false;
  const int center = (region.first + region.last - step) / 2;
  const int radius = std::min(span / 2, step / 3);
  for (int y : rows) {
    if (std::abs(y - center) > radius && std::abs(y - center - step) > radius) return false;
  }
  return true;
}

// Dense solid fills can vastly outvote the small amount of text that actually
// identifies a row. Check edges separately, across columns and vertical bands.
bool verify(const QImage& a, const QImage& b, Alignment& m, Region& stationary,
            Region& changedArea) {
  const int w = b.width(), h = b.height(), dy = m.dy, dx = m.dx;
  const int start = m.top + std::max(0, -dy), end = m.end - std::max(0, dy);
  const int overlap = end - start;
  if (overlap < 32) return false;
  const int sx = std::max(1, w / 230), sy = std::max(1, h / 400);
  const int count = verificationColumns(w);
  std::vector<Evidence> columns(count);
  std::array<Evidence, gutterWidth / 8> gutter{};
  Evidence edges;
  Region conflict;
  Region redraw;
  QRgb background = 0;
  int changed = 0, flat = 0, detail = 0;
  std::vector<int> rows;
  int same = 0, different = 0;
  for (int y = start; y < end; y += sy) {
    const auto* old = line(a, y + dy);
    const auto* now = line(b, y);
    const auto* oldHere = line(a, y);
    const auto* newThere = line(b, y + dy);
    // The wide-screen stride can skip a whole digit. Verify the same gutter
    // as vote() at pixel spacing, without giving it extra votes in the page.
    if (w >= 512) {
      for (int i = 0; i < gutterWidth; ++i) {
        const int x = 2 + std::max(0, -dx) + i, u = x + dx;
        if (!hasEdge(old + u, now + x)) continue;
        if (similar(now[x], oldHere[x]) && similar(old[u], newThere[u])) continue;
        const bool ok = difference(old[u], now[x]) <= 54 && difference(old[u + 1], now[x + 1]) <= 54;
        gutter[i / 8].record(ok, y, start, overlap);
      }
    }
    for (int x = 2 + std::max(0, -dx) + y % sx; x < w - std::max(2, w / 50) - std::max(0, dx);
         x += sx) {
      const int u = x + dx;
      const auto p = old[u], q = now[x];
      if (p == q && p == oldHere[x] && q == newThere[u]) continue;
      const int residual = difference(p, q);
      const bool stillNow = similar(q, oldHere[x]), stillOld = similar(p, newThere[u]);
      if (residual > 12 && !dx) changedArea.include(x, y);
      if (residual > 12 && !dx && !stillNow && !stillOld) {
        redraw.include(x, y);
        if (!changed++) background = p;
        if (similar(p, background)) ++flat;
        if (difference(q, now[x + 1]) > 24) ++detail;
      }
      if (residual > 12 && (stillNow || stillOld) && !dx) stationary.include(x, y);
      if (!stillNow && !stillOld) {
        if (residual <= 10)
          ++same;
        else
          ++different;
      }
      if (stillNow && stillOld) continue;
      if (!hasEdge(old + u, now + x)) continue;
      const bool ok = residual <= 54 && difference(old[u + 1], now[x + 1]) <= 54;
      edges.record(ok, y, start, overlap);
      columns[x * count / w].record(ok, y, start, overlap);
      if (!ok) {
        conflict.include(x, y);
        if (rows.empty() || rows.back() != y) rows.push_back(y);
      }
    }
  }
  for (const auto& strip : gutter)
    if (strip.conflicting()) return false;
  // A flat placeholder changing into a picture can introduce far more
  // edges than the rest of a text page. Keep its location for confirmation
  // from a later frame. Only matching evidence outside it counts.
  if (changed >= 40 && flat * 10 >= changed * 9 && detail >= 8 &&
      redraw.right - redraw.left >= 20 && redraw.last - redraw.first >= 16 &&
      redraw.right - redraw.left < w * 2 / 3 && redraw.last - redraw.first < overlap / 2) {
    const auto box = QRect(QPoint(redraw.left, redraw.first), QPoint(redraw.right, redraw.last));
    m.loaded = box.adjusted(-sx, -sy, sx, sy).intersected(QRect(0, start, w, overlap));
  }
  // Sparse text, very narrow row-number gutters and gradients may provide
  // few edges. Only accept them with an almost exact moving-pixel match.
  if (edges.hits < 16 || edges.last - edges.first < std::min(42, overlap / 3))
    return same >= 12 && same > different * 20 && edges.misses <= 2;
  if (edges.hits * 22 >= edges.misses * 78 &&
      std::none_of(columns.begin(), columns.end(),
                   [](const Evidence& c) { return c.conflicting(); }))
    return true;
  const bool loading = !m.loaded.isEmpty();
  if (!loading && !isolatedConflict(conflict, rows, std::abs(dy), w, h, overlap)) return false;
  // Do not rely on evidence inside the patch we have decided to ignore.
  const int left = loading ? m.loaded.left() : conflict.left;
  const int right = loading ? m.loaded.right() : conflict.right;
  int support = 0, outside = 0;
  for (int i = 0; i < count; ++i) {
    if ((i + 1) * w / count <= left || i * w / count > right) {
      if (columns[i].conflicting()) return false;
      support += columns[i].hits;
      outside += columns[i].misses;
    }
  }
  return support >= 32 && support > outside * 8 && (loading || edges.hits > edges.misses);
}

// Recovery path for slight sideways jitter and partial redraws. Look for
// distinctive local shapes instead of trying every possible translated frame.
struct Feature {
  quint32 hash = 0;
  int x = -1, y = 0, incomingX = -1, incomingY = 0;
};
struct Support {
  int count = 0, top = 0, bottom = 0;
  int left = 0, right = 0;
};

Alignment estimate(const QImage& a, const QImage& b, quint32 mask) {
  const int w = a.width(), h = a.height();
  int capacity = 8192;
  while (capacity < std::min(1024, w) * h / 10 && capacity < 262144) capacity *= 2;
  std::vector<Feature> index(capacity);
  for (const auto* image : {&a, &b}) {
    for (int y = 3; y < h - 3; ++y) {
      const auto* up = line(*image, y - 3);
      const auto* mid = line(*image, y);
      const auto* down = line(*image, y + 3);
      // Keep work bounded on wide monitors. Include the row-number gutter.
      const int interval = w > 1200 ? (w + 5) / 6 : w;
      for (int start = 0; start < w; start += interval) {
        const int end = std::min(w - w / 50 - 6, w <= 1200 ? w : start ? start + 112 : 240);
        const int first = std::max(6, start);
        // An entire run of identical pixels cannot contain a horizontal
        // edge. Skip it using the platform's optimized comparison.
        if (end <= first ||
            !std::memcmp(mid + first, mid + first + 1, size_t(end - first) * sizeof(QRgb)))
          continue;
        for (int x = first; x < end; ++x) {
          if (std::abs(qGreen(mid[x]) - qGreen(mid[x + 1])) < 42) continue;
          quint32 hash = quint32(x / 64 + 1);
          for (auto color : {up[x - 4], up[x], up[x + 4], mid[x - 5], mid[x], mid[x + 1],
                             mid[x + 5], down[x - 4], down[x], down[x + 4]})
            hash = (hash ^ (color & mask)) * 16777619u;
          // Include adjacent glyphs. A single digit repeats frequently in
          // a table gutter, especially after quantizing antialiased edges.
          if (mask != 0xffffff && x >= 12 && x + 12 < w) {
            for (auto color : {mid[x - 12], mid[x - 8], mid[x + 8], mid[x + 12]})
              hash = (hash ^ (color & mask)) * 16777619u;
          }
          hash ^= hash >> 16;
          auto& f = index[hash & (capacity - 1)];
          if (image == &a) {
            f.hash = hash;
            f.x = f.x == -1 ? x : -2;
            f.y = y;
          } else if (f.x >= 0 && f.hash == hash) {
            f.incomingX = f.incomingX == -1 ? x : -2;
            f.incomingY = y;
          }
        }
      }
    }
  }
  constexpr int columns = maxDrift * 2 + 1;
  std::vector<Support> votes((2 * h + 1) * columns);
  for (const auto& f : index) {
    if (f.x < 0 || f.incomingX < 0) continue;
    const int dx = f.x - f.incomingX, dy = f.y - f.incomingY;
    if (std::abs(dx) > maxDrift || !dy || std::abs(dy) > h - std::max(32, h / 5)) continue;
    auto& v = votes[(dy + h) * columns + dx + maxDrift];
    if (!v.count++) {
      v.top = f.incomingY;
      v.left = f.incomingX;
    }
    v.top = std::min(v.top, f.incomingY);
    v.bottom = std::max(v.bottom, f.incomingY);
    v.left = std::min(v.left, f.incomingX);
    v.right = std::max(v.right, f.incomingX);
  }
  int winner = 0, second = 0;
  for (int i = 1; i < int(votes.size()); ++i) {
    if (votes[i].count > votes[winner].count) {
      second = winner;
      winner = i;
    } else if (votes[i].count > votes[second].count) {
      second = i;
    }
  }
  const auto& best = votes[winner];
  if (best.count < 10 || best.count <= votes[second].count * 2) return {};
  // In a small grid the only common detail may be the captions on one
  // line. Require strong support from distant cells in that case.
  if (best.bottom - best.top < 32 &&
      (best.bottom - best.top < 8 || best.count < 48 || best.right - best.left < w / 3))
    return {};
  Alignment m;
  m.dy = winner / columns - h;
  m.dx = winner % columns - maxDrift;
  m.seam = (best.bottom + best.top) / 2;
  return m;
}

// After registering the page, a translucent control leaves a pair of
// disagreement bands. Their outer edges reveal its screen bounds, even
// when the underlying document changes every pixel of the control.
QRect pairedCover(const QImage& a, const QImage& b, const Region& area, const Alignment& m) {
  const int w = a.width(), h = a.height(), step = std::abs(m.dy);
  if (area.right < 0 || m.dx || !m.loaded.isEmpty() || area.right - area.left > w / 3 ||
      area.last - area.first < step + 5 || area.last - area.first > step + h / 3)
    return {};
  const int sx = 4 + w / 115, sy = 4 + h / 200;
  const int start = m.top + std::max(0, -m.dy), end = m.end - std::max(0, m.dy);
  if (area.first <= start + sy || area.last >= end - sy) return {};
  const int left = std::max(0, area.left - sx), right = std::min(w, area.right + sx + 1);
  if ((right - left) * (area.last - area.first + 2 * sy) > 1000000) return {};
  std::vector<std::pair<int, int>> spans(right - left, {h, -1});
  const int first = area.first - sy;
  std::vector<int> conflicts(area.last + sy - first + 1);
  Region bounds;
  for (int y = first; y <= area.last + sy; ++y) {
    const auto* p = line(a, y + m.dy);
    const auto* q = line(b, y);
    for (int x = left; x < right; ++x) {
      if (difference(p[x], q[x]) <= 3) continue;
      ++conflicts[y - first];
      auto& span = spans[x - left];
      span.first = std::min(span.first, y);
      span.second = y;
      bounds.include(x, y);
    }
  }
  const int width = bounds.right - bounds.left + 1;
  const int height = bounds.last - bounds.first + 1 - step;
  if (width < 10 || height < 10 || width > w / 3 || height > h / 3) return {};
  // A single changing picture can have the same outer bounds. Between
  // the two silhouettes both frames must show the same document (or the
  // same blend), especially when the two silhouettes are far apart.
  if (std::abs(height - step) >= 6) {
    int gap = 0;
    for (int y = std::min(height, step); y < std::max(height, step); ++y)
      gap += conflicts[bounds.first + y - first];
    if (gap * 2 > width * std::abs(height - step)) return {};
  }
  int both = 0;
  for (const auto& span : spans)
    if (span.second - span.first + 1 >= step + height / 2) ++both;
  if (both * 2 < width) return {};
  return QRect(bounds.left, bounds.first + std::max(0, m.dy), width, height);
}

// A fixed button has an outline at the same screen coordinates in both
// frames, but its pixels contradict the moving document. Link nearby outline
// cells, then confine repairs to compact, well supported components.
void locateControls(const QImage& a, const QImage& b, const Region& region, Alignment& m) {
  if (m.dx || region.right < 0) return;
  const int w = a.width(), h = a.height(), delta = std::abs(m.dy);
  const int margin = 10 + w / 230;
  const int left = std::max(1, region.left - margin);
  const int right = std::min(w - 1, region.right + margin + 1);
  const int start = std::max({1, m.top, region.first - delta - 4});
  const int end = std::min({h - 1, m.end, region.last + delta + 5});
  if (end <= start || (right - left) * (end - start) > 1800000) return;
  constexpr int cell = 10;
  const int cols = (right - left + cell - 1) / cell;
  const int rows = (end - start + cell - 1) / cell;
  struct Outline {
    QRect bounds;
    int pixels = 0, conflicts = 0;
  };
  std::vector<Outline> cells(cols * rows);
  // Track stable, solid button faces even when changing content splits
  // their outlines or only a thin strip is exposed by a small scroll.
  struct Face {
    QRgb color = 0;
    Outline shape;
  };
  std::array<Face, 256> faces{};
  for (int y = start; y < end; ++y) {
    auto p = line(a, y), q = line(b, y);
    auto above = line(a, y - 1), below = line(a, y + 1);
    auto aboveNow = line(b, y - 1), belowNow = line(b, y + 1);
    auto old = y + m.dy >= m.top && y + m.dy < m.end ? line(a, y + m.dy) : nullptr;
    auto now = y - m.dy >= m.top && y - m.dy < m.end ? line(b, y - m.dy) : nullptr;
    for (int x = left; x < right; ++x) {
      if (p[x] != q[x]) continue;
      const bool oldConflict = old && difference(p[x], old[x]) > 54;
      const bool newConflict = now && difference(p[x], now[x]) > 54;
      auto& face = faces[(p[x] * 2654435761u) >> 24];
      if (!face.shape.pixels) face.color = p[x];
      if (face.color == p[x]) {
        ++face.shape.pixels;
        face.shape.bounds |= QRect(x, y, 1, 1);
        if (oldConflict || newConflict) ++face.shape.conflicts;
      }
      // A solid button can straddle a changing background. Allow that
      // outside edge only if this side is not the moving background.
      const auto edge = [&](QRgb before, QRgb after) {
        if (difference(p[x], before) < 24 || difference(p[x], after) < 24) return false;
        if (before == after || (oldConflict && newConflict)) return true;
        return (oldConflict && old[x] != line(b, y + m.dy)[x]) ||
               (newConflict && now[x] != line(a, y - m.dy)[x]);
      };
      if (!edge(p[x - 1], q[x - 1]) && !edge(p[x + 1], q[x + 1]) && !edge(above[x], aboveNow[x]) &&
          !edge(below[x], belowNow[x]))
        continue;
      auto& c = cells[(y - start) / cell * cols + (x - left) / cell];
      ++c.pixels;
      c.bounds |= QRect(x, y, 1, 1);
      if (oldConflict || newConflict) ++c.conflicts;
    }
  }
  for (const auto& face : faces) {
    const auto& s = face.shape;
    const QRect box = s.bounds;
    if (box.width() < 12 || box.height() < 12 || box.width() > w / 3 || box.height() > h / 3 ||
        box.left() <= left || box.right() >= right - 1 || box.top() <= start ||
        box.bottom() >= end - 1 || s.conflicts < 12 || s.pixels * 2 < box.width() * box.height())
      continue;
    // A moving solid bar may overlap itself. Its paint continues past
    // the shared rectangle in one of the two original views.
    int continued = 0;
    for (int x = box.left(); x <= box.right(); ++x) {
      for (int y : {box.top() - 1, box.bottom() + 1})
        continued += (line(a, y)[x] == face.color) != (line(b, y)[x] == face.color);
    }
    if (continued * 3 >= box.width()) continue;
    m.covers.push_back(box);
    if (m.covers.size() == 12) return;
  }
  if (!m.covers.empty()) return;
  std::vector<int> todo;
  for (int i = 0; i < int(cells.size()); ++i) {
    if (cells[i].pixels < 2) continue;
    todo.push_back(i);
    Outline group;
    while (!todo.empty()) {
      const int id = todo.back();
      todo.pop_back();
      auto& c = cells[id];
      if (c.pixels < 2) continue;
      group.pixels += c.pixels;
      group.conflicts += c.conflicts;
      group.bounds |= c.bounds;
      c.pixels = 0;
      const int x = id % cols, y = id / cols;
      for (int j = std::max(0, y - 1); j <= std::min(rows - 1, y + 1); ++j)
        for (int k = std::max(0, x - 1); k <= std::min(cols - 1, x + 1); ++k)
          if (cells[j * cols + k].pixels >= 2) todo.push_back(j * cols + k);
    }
    const auto box = group.bounds;
    if (group.conflicts < 10 || group.pixels < 24 || box.width() < 6 || box.height() < 6 ||
        box.width() > w / 3 || box.height() > h / 3)
      continue;
    m.covers.push_back(box.intersected(QRect(0, m.top, w, m.end - m.top)));
    if (m.covers.size() == 12) return;
  }
}

}  // namespace

Alignment align(const QImage& before, const QImage& after) {
  const int h = after.height(), w = after.width();
  int top = 0, end = h;
  const auto equalRow = [&](int y) {
    return std::memcmp(line(before, y), line(after, y), size_t(w) * 4) == 0;
  };
  while (top < end && equalRow(top)) ++top;
  while (top < end && equalRow(end - 1)) --end;
  if (end - top < 32) return {};

  Alignment m = vote(before, after, 0xffffff);
  if (!m.dy) m = vote(before, after, 0xe0e0e0);
  Region region, changed;
  const auto accepted = [&] {
    if (!m.dy) return false;
    m.top = top;
    m.end = end;
    region = {};
    changed = {};
    return verify(before, after, m, region, changed);
  };
  if (!accepted()) {
    const int rejected = m.dy;
    m = estimate(before, after, 0xffffff);
    if (!m.dy) m = estimate(before, after, 0x808080);
    if ((!m.dx && m.dy == rejected) || !accepted()) return {};
  }
  m.seam = std::clamp(m.seam, top + std::max(0, -m.dy), end - std::max(0, m.dy));
  const auto cover = pairedCover(before, after, changed, m);
  // Repeated blank row padding is not evidence of a fixed toolbar.
  if (m.top < 16) m.top = 0;
  if (h - m.end < 16) m.end = h;
  if (!cover.isEmpty())
    m.covers.push_back(cover);
  else
    locateControls(before, after, region, m);
  std::sort(m.covers.begin(), m.covers.end(),
            [](const QRect& a, const QRect& b) { return a.left() < b.left(); });
  return m;
}
}  // namespace scroll
