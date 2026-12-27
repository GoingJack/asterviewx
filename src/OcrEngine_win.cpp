#include "OcrEngine.h"
#include "OcrTesseract.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>

#include <QCoreApplication>
#include <QTransform>

#include <cstring>

namespace Ocr {
namespace {
using winrt::Windows::Media::Ocr::IOcrEngineStatics;
using winrt::Windows::Media::Ocr::OcrEngine;

struct Apartment {
  Apartment() { winrt::init_apartment(winrt::apartment_type::multi_threaded); }
  ~Apartment() { winrt::uninit_apartment(); }
};

// A worker can own the last COM apartment, especially in headless sessions.
// Use uncached factories scoped to this apartment. A global factory cache can
// otherwise outlive its DLL, and clearing it would race with other previews.
template <typename Class, typename Interface>
Interface localFactory() {
  winrt::hresult_error error;
  auto factory = winrt::try_get_activation_factory<Class, Interface>(error);
  if (!factory) throw error;
  return factory;
}

QString fromWinrt(const winrt::hstring& value) {
  return QString::fromWCharArray(value.c_str(), static_cast<int>(value.size()));
}

QString setupHint() {
  return QCoreApplication::translate("OcrEngine",
      "Install an OCR language in Windows Settings or add Tesseract to the ocr folder.");
}

OcrEngine createEngine(const QString& language) {
  const auto factory = localFactory<OcrEngine, IOcrEngineStatics>();
  const auto installed = factory.AvailableRecognizerLanguages();
  for (const auto& candidate : installed) {
    // The Simplified Chinese recognizer also reads Latin words in mixed screenshots.
    const auto tag = fromWinrt(candidate.LanguageTag());
    if (language.isEmpty() ? tag.startsWith("zh-Hans", Qt::CaseInsensitive) : tag == language)
      return factory.TryCreateFromLanguage(candidate);
  }
  if (!language.isEmpty()) return nullptr;
  if (auto engine = factory.TryCreateFromUserProfileLanguages()) return engine;
  if (installed.Size()) return factory.TryCreateFromLanguage(installed.GetAt(0));
  return nullptr;
}
}  // namespace

QStringList availableLanguages() {
  if (Tesseract::isBundled()) return Tesseract::availableLanguages();
  QStringList tags;
  try {
    Apartment apartment;
    const auto factory = localFactory<OcrEngine, IOcrEngineStatics>();
    for (const auto& language : factory.AvailableRecognizerLanguages())
      tags.append(fromWinrt(language.LanguageTag()));
  } catch (const winrt::hresult_error&) {
    // recognize() reports an actionable message if Windows OCR is unavailable.
  }
  return tags;
}

Result recognize(const QImage& image, const QString& language) {
  if (Tesseract::isBundled()) return Tesseract::recognize(image, language);
  using namespace winrt::Windows::Graphics::Imaging;
  try {
    Apartment apartment;
    const auto engine = createEngine(language);
    if (!engine) return {{}, setupHint()};

    // Opaque Qt RGB32 pixels have BGRA byte order on Windows. Respect both strides.
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    const auto factory = localFactory<SoftwareBitmap, ISoftwareBitmapFactory>();
    const auto bitmap = factory.CreateWithAlpha(BitmapPixelFormat::Bgra8, rgb.width(), rgb.height(),
                                                BitmapAlphaMode::Ignore);
    {
      const auto buffer = bitmap.LockBuffer(BitmapBufferAccessMode::Write);
      const auto plane = buffer.GetPlaneDescription(0);
      const auto memory = buffer.CreateReference();
      auto* pixels = memory.data() + plane.StartIndex;
      for (int y = 0; y < rgb.height(); ++y)
        std::memcpy(pixels + y * plane.Stride, rgb.constScanLine(y), rgb.width() * 4);
    }

    const auto recognized = engine.RecognizeAsync(bitmap).get();
    // BoundingRect is measured on the deskewed image, about its center.
    QTransform transform;
    if (const auto angle = recognized.TextAngle()) {
      const QPointF center = QRectF(image.rect()).center();
      transform.translate(center.x(), center.y()).rotate(angle.Value())
          .translate(-center.x(), -center.y());
    }
    Result result;
    for (const auto& row : recognized.Lines()) {
      Line line;
      for (const auto& word : row.Words()) {
        const auto box = word.BoundingRect();
        const QRectF bounds = transform.mapRect(QRectF(box.X, box.Y, box.Width, box.Height));
        line.append(Word{fromWinrt(word.Text()), bounds});
      }
      if (!line.isEmpty()) result.lines.append(line);
    }
    return result;
  } catch (const winrt::hresult_error& error) {
    const auto code = QStringLiteral("0x%1").arg(static_cast<quint32>(error.code()),
                                                8, 16, QLatin1Char('0'));
    return {{}, QCoreApplication::translate("OcrEngine", "Windows OCR failed (%1).").arg(code)
                    + '\n' + setupHint()};
  }
}
}  // namespace Ocr
