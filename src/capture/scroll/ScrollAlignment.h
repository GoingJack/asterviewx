#pragma once

#include <QImage>
#include <vector>

namespace scroll {
// Both frames use screen coordinates. (x, y) in the incoming frame corresponds
// to (x + dx, y + dy) in the reference. The moving rows are [top, end).
struct Alignment {
  int dy = 0, seam = 0;
  int dx = 0;
  int top = 0, end = 0;
  std::vector<QRect> covers;  // Fixed controls inside the scrolling surface.
  QRect loaded;               // A low-detail placeholder acquired texture in the overlap.
};

constexpr int maxDrift = 4;
// Do not average a narrow column of conflicting row numbers into the
// hundreds of identical cells next to it on a wide display.
inline int verificationColumns(int width) {
  return qBound(16, (width + 31) / 32, 256);
}
Alignment align(const QImage& before, const QImage& after);
bool localChange(const QImage& before, const QImage& after);

inline int difference(QRgb a, QRgb b) {
  return qMax(qAbs(qGreen(a) - qGreen(b)),
              qMax(qAbs(qRed(a) - qRed(b)), qAbs(qBlue(a) - qBlue(b))));
}
inline const QRgb* line(const QImage& image, int y) {
  return reinterpret_cast<const QRgb*>(image.constScanLine(y));
}
}  // namespace scroll
