#pragma once

#include <QImage>
#include <deque>
#include <vector>

namespace scroll {
struct Alignment;
}

// A vertical document in native screen pixels. Row zero is the top of the
// first viewport. Scrolling up grows the document into negative coordinates.
class ScrollStitcher final {
 public:
  enum class Result { Added, Revisited, Unchanged, NoMatch, Limit, Invalid };
  enum class Edit { TrimAbove, TrimBelow, Undo };
  static constexpr int minWidth = 64;
  static constexpr int minHeight = 96;
  static constexpr int maxHeight = 32000;
  static constexpr qint64 maxPixels = 48LL * 1024 * 1024;
  static bool fits(int width, int height) {
    return height <= maxHeight && qint64(width) * height <= maxPixels;
  }

  Result append(const QImage& viewport);
  bool edit(Edit action);
  bool canUndo() const { return !edits_.empty(); }
  QSize size() const { return {last_.width() - trim(), end_ - first_}; }
  int position() const { return position_ - first_; }
  int shift() const { return shift_; }
  int movingHeight() const { return last_.height() - header_ - footer_; }
  int trim() const { return left_ + right_; }
  bool recovered() const { return recovered_; }
  bool obstructed() const { return obstructed_; }
  int revision() const { return revision_; }
  bool pending() const { return !update_.isNull(); }
  // Some capture backends stop producing frames when the page settles.
  bool settle();
  QImage preview(QSize bounds) const;
  QImage image() const;

 private:
  static constexpr int tileRows = 128;
  bool write(const QImage& frame, int origin, int first, int end, int offset,
             const std::vector<QRect>& controls);
  const uchar* row(int y) const;
  uchar* mutableRow(int documentY);
  bool findPosition(const QImage& frame, int& origin) const;
  void includeViewport();
  void repairControls(const QImage& frame, const scroll::Alignment& match);
  bool stageUpdate(const QImage& frame, bool smallChange);
  void clearUpdate();

  QImage last_, rejected_;
  std::deque<QImage> tiles_;
  int tileOrigin_ = 0;
  int top_ = 0;
  int bottom_ = 0;  // Exclusive.
  // Cropping changes the output range, not the tiles or matching history.
  // Only remember the old boundary, never a second copy of the image.
  struct Boundary {
    Edit action;
    int previous;
  };
  std::deque<Boundary> edits_;
  int first_ = 0, end_ = 0;
  int position_ = 0, shift_ = 0;
  int header_ = 0, footer_ = 0;
  // Document columns are anchored to the first viewport. Only expose
  // columns that have been captured all the way down the document.
  int offset_ = 0, left_ = 0, right_ = 0;
  int revision_ = 0;
  bool recovered_ = false, obstructed_ = false;

  QImage update_;
  QRect updateArea_;
  int stableFrames_ = 0;
};
