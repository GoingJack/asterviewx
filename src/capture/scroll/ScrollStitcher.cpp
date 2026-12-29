#include "ScrollStitcher.h"

#include "ScrollAlignment.h"

#include <algorithm>
#include <cstring>

using scroll::difference;
using scroll::line;

ScrollStitcher::Result ScrollStitcher::append(const QImage& viewport) {
  if (viewport.width() < minWidth || viewport.height() < minHeight ||
      (!last_.isNull() && viewport.size() != last_.size()))
    return Result::Invalid;
  const int h = viewport.height(), w = viewport.width();
  if (!fits(w, h)) return Result::Limit;
  auto frame = viewport.convertToFormat(QImage::Format_RGB32);
  if (frame.isNull()) return Result::Invalid;
  shift_ = 0;
  recovered_ = false;
  if (last_.isNull()) {
    if (!write(frame, 0, 0, h, 0, {})) return Result::Invalid;
    last_ = std::move(frame);
    bottom_ = end_ = h;
    ++revision_;
    return Result::Added;
  }

  if (!rejected_.isNull() && frame == rejected_) return Result::NoMatch;
  rejected_ = {};
  if (pending() && update_ == frame) {
    if (++stableFrames_ >= 3) settle();
    return Result::Unchanged;
  }
  if (frame == last_) {
    clearUpdate();
    return Result::Unchanged;
  }
  if (scroll::localChange(last_, frame)) {
    stageUpdate(frame, true);
    return Result::Unchanged;
  }

  const auto m = scroll::align(last_, frame);
  if (!m.dy) {
    int origin;
    if (findPosition(frame, origin)) {
      clearUpdate();
      shift_ = origin - position_;
      position_ = origin;
      last_ = std::move(frame);
      includeViewport();
      recovered_ = true;
      return Result::Revisited;
    }
    if (stageUpdate(frame, false)) return Result::Unchanged;
    rejected_ = std::move(frame);
    return Result::NoMatch;
  }
  const int next = position_ + m.dy, offset = offset_ + m.dx;
  const int left = std::max(left_, offset), right = std::max(right_, -offset);
  if (left + right > scroll::maxDrift || w - left - right < minWidth) {
    clearUpdate();
    rejected_ = std::move(frame);
    return Result::NoMatch;
  }
  const int height = std::max(bottom_, next + h) - std::min(top_, next);
  if (!fits(w, height)) return Result::Limit;
  if (pending()) {
    // The page moved before the quiet period expired. Confirm the same
    // content at its translated position before updating the previous tiles.
    const auto visible = updateArea_.intersected(QRect(m.dx, m.top + m.dy, w, m.end - m.top));
    if (visible.width() >= 16 && visible.height() >= 12) {
      int total = 0, matches = 0;
      for (int y = visible.top(); y <= visible.bottom(); y += 2) {
        const auto* now = line(frame, y - m.dy);
        const auto* old = line(update_, y);
        for (int x = visible.left(); x <= visible.right(); x += 3) {
          ++total;
          matches += difference(now[x - m.dx], old[x]) <= 10;
        }
      }
      if (matches * 100 >= total * 98) settle();
    }
    clearUpdate();
  }
  header_ = m.top;
  footer_ = h - m.end;
  const bool added = height != bottom_ - top_;
  if (added) {
    const bool down = next + h > bottom_;
    if (!write(frame, next, down ? m.seam : 0, down ? h : m.seam, offset, m.covers))
      return Result::Invalid;
    top_ = std::min(top_, next);
    bottom_ = std::max(bottom_, next + h);
    left_ = left;
    right_ = right;
  }
  if (!m.covers.empty()) repairControls(frame, m);
  if (!m.loaded.isEmpty() && std::none_of(m.covers.begin(), m.covers.end(), [&](const QRect& box) {
        return box.intersects(m.loaded);
      })) {
    update_ = frame;
    updateArea_ = m.loaded;
    stableFrames_ = 1;
  }
  shift_ = m.dy;
  position_ = next;
  offset_ = offset;
  last_ = std::move(frame);
  includeViewport();
  return added ? Result::Added : Result::Revisited;
}

void ScrollStitcher::includeViewport() {
  const int end = position_ + last_.height();
  if (first_ > position_ || end_ < end) {
    first_ = std::min(first_, position_);
    end_ = std::max(end_, end);
    ++revision_;
  }
  // Scrolling back over a cut can already have restored it.
  while (!edits_.empty()) {
    const auto& cut = edits_.back();
    if (cut.action == Edit::TrimAbove ? first_ > cut.previous : end_ < cut.previous) break;
    edits_.pop_back();
  }
}

bool ScrollStitcher::edit(Edit action) {
  if (last_.isNull()) return false;
  if (action == Edit::Undo) {
    if (edits_.empty()) return false;
    const auto cut = edits_.back();
    edits_.pop_back();
    (cut.action == Edit::TrimAbove ? first_ : end_) = cut.previous;
    includeViewport();
  } else {
    const bool above = action == Edit::TrimAbove;
    auto& boundary = above ? first_ : end_;
    const int next = above ? position_ : position_ + last_.height();
    if (boundary == next) return false;
    if (edits_.size() == 64) edits_.pop_front();
    edits_.push_back({action, boundary});
    boundary = next;
  }
  ++revision_;
  return true;
}

bool ScrollStitcher::write(const QImage& frame, int origin, int first, int end, int offset,
                           const std::vector<QRect>& controls) {
  // Allocate all new tiles before modifying the previous valid result.
  const int w = frame.width();
  while (origin + first < tileOrigin_) {
    QImage tile(w, tileRows, QImage::Format_RGB32);
    if (tile.isNull()) return false;
    tiles_.push_front(std::move(tile));
    tileOrigin_ -= tileRows;
  }
  while (origin + end > tileOrigin_ + int(tiles_.size()) * tileRows) {
    QImage tile(w, tileRows, QImage::Format_RGB32);
    if (tile.isNull()) return false;
    tiles_.push_back(std::move(tile));
  }
  const int left = std::max(left_, offset), right = w - std::max(right_, -offset);
  for (int y = first; y < end; ++y) {
    auto* dest = mutableRow(origin + y);
    const auto* src = frame.constScanLine(y);
    int start = left;
    // Keep unobscured pixels already seen in the overlap. New rows always
    // contain actual screenshot pixels, even if a control never moves away.
    if (!controls.empty() && origin + y >= top_ + header_ && origin + y < bottom_ - footer_) {
      for (const auto& box : controls) {
        if (y < box.top() || y > box.bottom()) continue;
        const int stop = std::min(right, box.left() + offset);
        if (start < stop)
          std::memcpy(dest + start * 4, src + (start - offset) * 4, size_t(stop - start) * 4);
        start = std::max(start, box.right() + 1 + offset);
      }
    }
    if (start < right)
      std::memcpy(dest + start * 4, src + (start - offset) * 4, size_t(right - start) * 4);
  }
  return true;
}

uchar* ScrollStitcher::mutableRow(int documentY) {
  const int offset = documentY - tileOrigin_;
  return tiles_[offset / tileRows].scanLine(offset % tileRows);
}

const uchar* ScrollStitcher::row(int y) const {
  const int offset = top_ + y - tileOrigin_;
  return tiles_[offset / tileRows].constScanLine(offset % tileRows) + left_ * 4;
}

// When an overlay moves off a document pixel, restore that pixel only from
// the newly exposed content. Never fill a blind spot with fabricated pixels.
void ScrollStitcher::repairControls(const QImage& frame, const scroll::Alignment& m) {
  bool hidden = false;
  for (const auto& box : m.covers) {
    const int x0 = std::max(box.left(), left_ - offset_);
    const int x1 = std::min(box.right() + 1, frame.width() - right_ - offset_);
    for (int y = box.top(); y <= box.bottom(); ++y) {
      const int incoming = y - m.dy;
      if (incoming < m.top || incoming >= m.end) {
        hidden = true;
        continue;
      }
      const auto* src = line(frame, incoming);
      auto* dest = reinterpret_cast<QRgb*>(mutableRow(position_ + y));
      for (int x = x0; x < x1; ++x) {
        bool covered = false;
        for (const auto& other : m.covers) {
          if (other.contains(x, incoming)) {
            covered = true;
            break;
          }
        }
        if (!covered) dest[x + offset_] = src[x];
      }
    }
    if (box.top() + m.dy < m.top || box.bottom() + m.dy >= m.end) hidden = true;
  }
  obstructed_ = hidden;
  ++revision_;
}

// A new picture can arrive after the first screenshot. Require an unchanged
// surrounding page, an initially low-detail patch and several stable frames.
// A caret, a hover tint or a changing movie must not repaint the document.
bool ScrollStitcher::stageUpdate(const QImage& frame, bool smallChange) {
  clearUpdate();
  const int w = frame.width(), h = frame.height();
  const int endX = w - w / 50;
  // Most lost jumps change both ends of the viewport. Probe inward from
  // the ends before scanning the interior of a possible loading image.
  int left = endX, right = -1;
  const auto expand = [&](int y) {
    const auto* old = line(last_, y);
    const auto* now = line(frame, y);
    if (!std::memcmp(old, now, size_t(endX) * 4)) return false;
    int x = 0;
    while (x < endX && difference(old[x], now[x]) <= 10) ++x;
    if (x == endX) return false;
    left = std::min(left, x);
    for (int i = endX - 1; i > right; --i) {
      if (difference(old[i], now[i]) > 10) {
        right = i;
        break;
      }
    }
    return true;
  };
  int top = 0, bottom = h - 1;
  while (top < h && !expand(top)) ++top;
  while (bottom > top && !expand(bottom)) --bottom;
  if (bottom - top < 19 || bottom - top > h * 2 / 3) return false;
  for (int y = top + 1; y < bottom; ++y) expand(y);
  const QRect area(QPoint(left, top), QPoint(right, bottom));
  if (area.width() < 24 || qint64(area.width()) * area.height() * 2 > qint64(w) * h) return false;
  int oldEdges = 0, newEdges = 0, changed = 0, samples = 0;
  const int step = std::max(1, std::min(area.width(), area.height()) / 100);
  for (int y = top; y < bottom; y += step) {
    auto p = line(last_, y), q = line(frame, y);
    for (int x = left; x < right; x += step) {
      oldEdges += difference(p[x], p[x + 1]) >= 20;
      newEdges += difference(q[x], q[x + 1]) >= 20;
      changed += difference(p[x], q[x]) >= 12;
      ++samples;
    }
  }
  if (changed < 64 || oldEdges * 12 > samples || newEdges < oldEdges + 8) return false;
  if (!smallChange && changed * 2 < samples) return false;
  update_ = frame;
  updateArea_ = area;
  stableFrames_ = 1;
  return true;
}

void ScrollStitcher::clearUpdate() {
  update_ = {};
  stableFrames_ = 0;
}

bool ScrollStitcher::settle() {
  if (!pending()) return false;
  const int first = std::max(updateArea_.top(), position_ > top_ ? header_ : 0);
  const int last = std::min(updateArea_.bottom() + 1,
                            last_.height() - (position_ + last_.height() < bottom_ ? footer_ : 0));
  const int x = std::max(updateArea_.left(), left_ - offset_);
  const int end = std::min(updateArea_.right() + 1, last_.width() - right_ - offset_);
  if (first >= last || x >= end) {
    clearUpdate();
    return false;
  }
  for (int y = first; y < last; ++y)
    std::memcpy(mutableRow(position_ + y) + (x + offset_) * 4, update_.constScanLine(y) + x * 4,
                size_t(end - x) * 4);
  last_ = std::move(update_);
  clearUpdate();
  ++revision_;
  return true;
}

// On a lost jump index only the incoming viewport, then look up rows from
// the existing document tiles. Memory stays bounded even for very long pages.
// A historical hit may move the viewport but can never add or rewrite rows.
bool ScrollStitcher::findPosition(const QImage& frame, int& origin) const {
  const int h = frame.height(), w = size().width(), travel = bottom_ - top_ - h;
  if (travel < 32 || left_ < offset_ || right_ < -offset_) return false;
  const int first = std::min(h / 3, header_), end = h - std::min(h / 3, footer_);
  struct Key {
    quint32 hash = 0;
    int y = -1;
  };
  struct Votes {
    int count = 0, top = 0, bottom = 0;
  };
  int capacity = 256;
  while (capacity < 4 * h) capacity *= 2;
  std::vector<Key> index(capacity);
  std::vector<Votes> votes(travel + 1);
  const int lanes = std::clamp(w / 60, 2, 8);
  for (int lane = 0; lane < lanes; ++lane) {
    std::fill(index.begin(), index.end(), Key{});
    const int x = w * lane / lanes, width = (lane + 1) * w / lanes - x;
    const auto signature = [&](const QRgb* row) {
      quint32 hash = 2166136261u;
      for (int i = 0; i < 16; ++i)
        hash = (hash ^ (row[x + (i * 2 + 1) * width / 32] & 0xf0f0f0)) * 16777619u;
      return hash ^ (hash >> 16);
    };
    for (int y = first; y < end; ++y) {
      const auto key = signature(line(frame, y) + (left_ - offset_));
      auto& entry = index[key & (capacity - 1)];
      entry.hash = key;
      entry.y = entry.y == -1 ? y : -2;
    }
    for (int y = first; y < travel + end; y += 2) {
      const auto key = signature(reinterpret_cast<const QRgb*>(row(y)));
      const auto& entry = index[key & (capacity - 1)];
      const int pos = y - entry.y;
      if (entry.y < 0 || entry.hash != key || pos < 0 || pos > travel) continue;
      auto& v = votes[pos];
      if (!v.count++) v.top = entry.y;
      v.top = std::min(v.top, entry.y);
      v.bottom = std::max(v.bottom, entry.y);
    }
  }
  auto best = std::max_element(votes.begin(), votes.end(),
                               [](const Votes& a, const Votes& b) { return a.count < b.count; });
  const int pos = int(best - votes.begin());
  if (pos + top_ == position_ || best->count < 6 || best->bottom - best->top < (end - first) / 4)
    return false;
  for (const auto& v : votes)
    if (&v != &*best && v.count * 2 >= best->count) return false;

  // Require agreement on actual pixels, especially text and row identifiers.
  int good = 0, bad = 0;
  const int count = scroll::verificationColumns(w);
  std::vector<int> edges(count), errors(count);
  const int sx = std::max(1, w / 320), sy = std::max(1, h / 500);
  for (int y = first; y < end; y += sy) {
    const auto* doc = reinterpret_cast<const QRgb*>(row(pos + y));
    const auto* now = line(frame, y) + (left_ - offset_);
    for (int x = y % sx; x + 1 < w - w / 50; x += sx) {
      const bool ok = difference(doc[x], now[x]) <= 12;
      if (ok)
        ++good;
      else
        ++bad;
      if (difference(doc[x], doc[x + 1]) > 32 || difference(now[x], now[x + 1]) > 32) {
        int band = x * count / w;
        ++edges[band];
        if (!ok) ++errors[band];
      }
    }
  }
  if (good < 30 * bad) return false;
  for (int i = 0; i < count; ++i)
    if (errors[i] > 6 && errors[i] * 5 > edges[i]) return false;
  origin = top_ + pos;
  return true;
}

QImage ScrollStitcher::preview(QSize bounds) const {
  if (last_.isNull() || bounds.isEmpty()) return {};
  const QSize dest = size().scaled(bounds, Qt::KeepAspectRatio).expandedTo({1, 1});
  QImage result(dest, QImage::Format_RGB32);
  if (result.isNull()) return {};
  const int w = size().width(), h = size().height();
  std::vector<int> columns(dest.width());
  for (int x = 0; x < dest.width(); ++x) columns[x] = int(qint64(x) * w / dest.width());
  for (int y = 0; y < dest.height(); ++y) {
    const auto* src =
        reinterpret_cast<const QRgb*>(row(first_ - top_ + int(qint64(y) * h / dest.height())));
    auto* dst = reinterpret_cast<QRgb*>(result.scanLine(y));
    for (int x = 0; x < dest.width(); ++x) dst[x] = src[columns[x]];
  }
  return result;
}

QImage ScrollStitcher::image() const {
  if (last_.isNull()) return {};
  QImage result(size(), QImage::Format_RGB32);
  if (result.isNull()) return {};
  for (int y = 0; y < result.height(); ++y)
    std::memcpy(result.scanLine(y), row(first_ - top_ + y), size_t(result.width()) * 4);
  return result;
}
