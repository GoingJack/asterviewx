#pragma once

#include <QImage>
#include <QRectF>
#include <QStringList>
#include <QVector>

namespace Ocr {
enum class Engine { Automatic, Windows, Tesseract };

struct Word {
  QString text;
  QRectF bounds;
};

using Line = QVector<Word>;
struct Result {
  QVector<Line> lines;
  QString error;
};

using Recognizer = Result (*)(const QImage&, const QString&);

// Called on a worker. Coordinates are in input pixels, measured from the top left.
// An empty language selects the platform default. Other tags come from availableLanguages().
QStringList availableLanguages();
Result recognize(const QImage& image, const QString& language);
}  // namespace Ocr
