#pragma once

#include "OcrEngine.h"

namespace Ocr::Tesseract {
#ifdef Q_OS_WIN
bool isBundled();
#endif
QStringList availableLanguages();
Result recognize(const QImage& image, const QString& language);
}  // namespace Ocr::Tesseract
