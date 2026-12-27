#pragma once

#include "OcrEngine.h"
#include "OcrTesseract.h"

#include <functional>

namespace Ocr {
// A page may have several strips. If one fails, retry the entire page with
// the same language, so text positions and line breaks come from one engine.
struct WindowsOcr {
  struct Backend {
    QStringList (*languages)();
    Recognizer recognize;
  };
  Backend system{Ocr::availableLanguages, Ocr::recognize};
  Backend portable{Tesseract::availableLanguages, Tesseract::recognize};

  Engine used = Engine::Automatic;
  QString fallbackReason;
  QStringList languages;
  Result run(Engine preference, const QString& language,
             const std::function<Result(Recognizer, const QString&)>& readPage);
};
}  // namespace Ocr
