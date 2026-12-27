#include "OcrLayout.h"

#include <QTextBoundaryFinder>

#include <algorithm>
#include <limits>

namespace Ocr {
namespace {
bool cjk(QChar ch) {
  const auto script = ch.script();
  return script == QChar::Script_Han || script == QChar::Script_Hiragana ||
         script == QChar::Script_Katakana || script == QChar::Script_Bopomofo ||
         (ch.unicode() >= 0x3000 && ch.unicode() <= 0x303f) ||
         (ch.unicode() >= 0xff01 && ch.unicode() <= 0xff60);
}

bool needsSpace(QChar left, QChar right, const QRectF& previous, const QRectF& next) {
  if (QStringLiteral(".,:;!?%)]}，。！？、：；％）】》」』”’").contains(right) ||
      QStringLiteral("([{（【《「『“‘$£¥").contains(left)) return false;

  // OCR often reports Chinese characters as separate words. Keep real gaps
  // between phrases and allow tighter spacing where Latin and Han meet.
  const qreal gap = qMax(next.left() - previous.right(), previous.left() - next.right());
  const qreal height = qMax(previous.height(), next.height());
  if (cjk(left) || cjk(right))
    return gap > height * (cjk(left) && cjk(right) ? 0.65 : 0.25);
  const auto joiners = QStringLiteral("'-/@_\\·");
  if (joiners.contains(left) || joiners.contains(right) ||
      QStringLiteral(".,:’").contains(left)) return gap > height * 0.15;
  // A Chinese recognizer can split a Latin word or number into several boxes.
  if (left.isDigit() && right.isDigit()) return gap > height * 0.34;
  if (left.script() == QChar::Script_Latin && right.script() == QChar::Script_Latin)
    return gap > height * 0.22;
  return true;
}
}  // namespace

Layout::Layout(const QVector<Line>& lines) {
  for (const auto& line : lines) {
    Row row;
    for (const auto& word : line) {
      const auto token = word.text.trimmed();
      if (token.isEmpty() || !word.bounds.isValid()) continue;
      if (row.spans.isEmpty()) {
        if (!text_.isEmpty()) text_ += '\n';
      } else if (needsSpace(text_.back(), token.front(), row.spans.last().bounds, word.bounds)) {
        text_ += ' ';
      }

      // Engines supply word boxes, not glyph advances. Estimate widths in
      // half-width units without splitting surrogate pairs or combining marks.
      const int start = text_.size();
      Span span{word.bounds, {{start, 0}}};
      QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, token);
      int offset = 0;
      qreal width = 0;
      while (offset < token.size()) {
        const auto ch = token.at(offset);
        width += cjk(ch) || ch.script() == QChar::Script_Hangul || ch.isHighSurrogate() ? 2 : 1;
        offset = finder.toNextBoundary();
        if (offset < 0) break;
        span.carets.append({start + offset, width});
      }
      const bool rtl = token.isRightToLeft();
      for (auto& caret : span.carets) {
        const qreal advance = word.bounds.width() * caret.x / width;
        caret.x = rtl ? word.bounds.right() - advance : word.bounds.left() + advance;
      }
      text_ += token;
      row.bounds |= word.bounds;
      row.spans.append(span);
    }
    if (!row.spans.isEmpty()) rows_.append(row);
  }
}

QVector<QRectF> Layout::rectangles(int start, int length) const {
  QVector<QRectF> result;
  if (start < 0 || start >= text_.size() || length <= 0) return result;
  const int end = start + qMin(length, int(text_.size()) - start);
  // Search may request a separate highlight for every match on the page.
  auto row = std::upper_bound(rows_.cbegin(), rows_.cend(), start,
                              [](int pos, const Row& r) { return pos < r.end(); });
  for (; row != rows_.cend() && row->start() < end; ++row) {
    for (const auto& span : row->spans) {
      const auto& stops = span.carets;
      if (stops.first().offset >= end) break;
      if (stops.last().offset <= start) continue;
      int first = 0, last = stops.size() - 1;
      while (stops[first + 1].offset <= start) ++first;
      while (stops[last - 1].offset >= end) --last;
      auto box = span.bounds;
      box.setLeft(qMin(stops[first].x, stops[last].x));
      box.setRight(qMax(stops[first].x, stops[last].x));
      result.append(box);
    }
  }
  return result;
}

const Layout::Row* Layout::rowAt(const QPointF& point, bool nearest) const {
  const Row* best = nullptr;
  bool withinLine = false;
  qreal distance = std::numeric_limits<qreal>::max();
  for (const auto& row : rows_) {
    if (!nearest && !row.bounds.contains(point)) continue;
    // Pulling past a short line's end should not select the longer line below.
    const bool sameHeight = point.y() >= row.bounds.top() && point.y() <= row.bounds.bottom();
    if (withinLine && !sameHeight) continue;
    // Sloping lines can have overlapping envelopes. Prefer actual word boxes
    // and leave wide gaps (e.g. between columns) available for panning.
    for (const auto& span : row.spans) {
      const auto& box = span.bounds;
      const qreal dx = point.x() - qBound(box.left(), point.x(), box.right());
      const qreal dy = point.y() - qBound(box.top(), point.y(), box.bottom());
      const qreal d = dx * dx + dy * dy;
      if (d == 0) return &row;
      if ((d < distance || (sameHeight && !withinLine)) &&
          (nearest || d <= box.height() * box.height())) {
        best = &row;
        withinLine = sameHeight;
        distance = d;
      }
    }
  }
  return best;
}

int Layout::positionAt(const QPointF& point, bool nearest) const {
  const auto* row = rowAt(point, nearest);
  if (!row) return -1;
  int position = -1;
  qreal distance = std::numeric_limits<qreal>::max();
  for (const auto& span : row->spans) {
    for (const auto& caret : span.carets) {
      const auto d = qAbs(point.x() - caret.x);
      if (d < distance) {
        distance = d;
        position = caret.offset;
      }
    }
  }
  return position;
}

QPair<int, int> Layout::lineAt(const QPointF& point) const {
  const auto* row = rowAt(point, false);
  if (!row) return {-1, 0};
  return {row->start(), row->end() - row->start()};
}
}  // namespace Ocr
