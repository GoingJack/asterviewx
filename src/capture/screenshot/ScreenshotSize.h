#pragma once

#include <QSize>
#include <QString>

enum class ScreenshotUnit { Points, Pixels };

struct ScreenshotSizeFormat {
  ScreenshotUnit unit = ScreenshotUnit::Points;
  QSizeF pixelsPerPoint{1, 1};

  QString label(QSize pixels, QSize points = {}) const {
    if (unit == ScreenshotUnit::Pixels)
      return QStringLiteral("%1 × %2 px").arg(pixels.width()).arg(pixels.height());
    if (!points.isEmpty())
      return QStringLiteral("%1 × %2 pt").arg(points.width()).arg(points.height());
    // Long captures can be scaled down for review. Measure the stitched
    // pixels at the original screen scale, including half points on Retina.
    const auto dimension = [](int value, qreal scale) {
      return QString::number(qRound64(value * 100.0 / scale) / 100.0, 'g', 9);
    };
    return QStringLiteral("%1 × %2 pt").arg(dimension(pixels.width(), pixelsPerPoint.width()),
                                            dimension(pixels.height(), pixelsPerPoint.height()));
  }
};
