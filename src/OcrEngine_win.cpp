#include "OcrEngine_win.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QSemaphore>
#include <QSharedPointer>
#include <QThread>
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

QString windowsHint() {
  return QCoreApplication::translate("OcrEngine",
      "Windows OCR is unavailable for this language. Check the OCR language packs in Windows Settings.");
}

// Windows uses regional tags such as en-US and zh-Hans-CN. The portable
// models use en and zh-Hans. Never substitute Simplified for Traditional.
QString modelTag(const QString& tag) {
  const auto lower = tag.toLower();
  const auto base = lower.section('-', 0, 0);
  if (base != "zh") return base;
  const auto subtag = lower.section('-', 1, 1);
  if (subtag == "hans" || subtag == "cn" || subtag == "sg") return "zh-hans";
  if (subtag == "hant" || subtag == "tw" || subtag == "hk" || subtag == "mo") return "zh-hant";
  return lower;
}

QString matchingTag(const QStringList& tags, const QString& language) {
  if (language.isEmpty()) return {};
  if (tags.contains(language)) return language;
  const auto model = modelTag(language);
  for (const auto& tag : tags)
    if (modelTag(tag) == model) return tag;
  return {};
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
  QStringList tags;
  try {
    Apartment apartment;
    const auto factory = localFactory<OcrEngine, IOcrEngineStatics>();
    for (const auto& language : factory.AvailableRecognizerLanguages())
      tags.append(fromWinrt(language.LanguageTag()));
  } catch (const winrt::hresult_error&) {
    // An unavailable WinRT factory is handled like an empty language list.
  }
  return tags;
}

Result recognize(const QImage& image, const QString& language) {
  using namespace winrt::Windows::Graphics::Imaging;
  try {
    Apartment apartment;
    const auto engine = createEngine(language);
    if (!engine) return {{}, windowsHint()};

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

    // A stalled recognizer must not block all subsequent jobs in this viewer.
    // WinRT may invoke Completed after cancellation, so the callback only
    // retains its own signal and never references the worker or its stack.
    const auto operation = engine.RecognizeAsync(bitmap);
    if (!operation) return {{}, windowsHint()};
    const auto done = QSharedPointer<QSemaphore>::create();
    operation.Completed([done](const auto&, auto) { done->release(); });
    QDeadlineTimer deadline(30000);
    while (!done->tryAcquire(1, 100)) {
      const bool cancelled = QThread::currentThread()->isInterruptionRequested();
      if (!cancelled && !deadline.hasExpired()) continue;
      operation.Cancel();
      if (cancelled) return {};
      return {{}, QCoreApplication::translate("OcrEngine", "Windows OCR timed out.")};
    }
    const auto recognized = operation.GetResults();
    if (!recognized) return {{}, windowsHint()};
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
    return {{}, QCoreApplication::translate("OcrEngine", "Windows OCR failed (%1).").arg(code)};
  }
}

Result WindowsOcr::run(Engine preference, const QString& language,
                       const std::function<Result(Recognizer, const QString&)>& readPage) {
  const auto interrupted = [] { return QThread::currentThread()->isInterruptionRequested(); };
  used = Engine::Automatic;
  fallbackReason.clear();
  const auto native = preference == Engine::Tesseract ? QStringList{} : system.languages();
  if (interrupted()) return {};
  const auto local = preference == Engine::Windows ? QStringList{} : portable.languages();
  languages = native;
  for (const auto& tag : local)
    if (matchingTag(native, tag).isEmpty()) languages.append(tag);
  if (interrupted()) return {};

  if (preference != Engine::Tesseract) {
    used = Engine::Windows;
    const auto tag = matchingTag(native, language);
    Result result;
    if (native.isEmpty() || (!language.isEmpty() && tag.isEmpty()))
      result.error = windowsHint();
    else
      result = readPage(system.recognize, tag);
    // An empty page is a valid recognition result, not an engine failure.
    if (interrupted() || result.error.isEmpty() || preference == Engine::Windows) return result;
    fallbackReason = result.error;
  }

  used = Engine::Tesseract;
  const auto tag = matchingTag(local, language);
  Result result;
  if (local.isEmpty())
    result.error = QCoreApplication::translate("OcrEngine",
        "Tesseract or its models are missing. Restore the ocr folder from the Windows package.");
  else if (!language.isEmpty() && tag.isEmpty())
    result.error = QCoreApplication::translate("OcrEngine", "Install Tesseract language files for the selected language.");
  else
    result = readPage(portable.recognize, tag);
  if (!result.error.isEmpty() && !fallbackReason.isEmpty())
    result.error.prepend(fallbackReason + '\n');
  return result;
}
}  // namespace Ocr
