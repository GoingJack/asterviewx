#import <Vision/Vision.h>

#include "OcrEngine.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace Ocr {
namespace {

QRectF pixelBounds(CGRect bounds, const QSize& size) {
  // Vision's normalized coordinates start at the bottom left.
  return QRectF(CGRectGetMinX(bounds) * size.width(), (1.0 - CGRectGetMaxY(bounds)) * size.height(),
                bounds.size.width * size.width(), bounds.size.height * size.height())
      .intersected(QRectF(QPointF(), size));
}

Line wordsForObservation(VNRecognizedTextObservation* observation, const QSize& size) {
  VNRecognizedText* candidate = [observation topCandidates:1].firstObject;
  if (!candidate) return {};
  const auto text = QString::fromNSString(candidate.string);
  const auto lineBounds = pixelBounds(observation.boundingBox, size);
  if (text.trimmed().isEmpty() || lineBounds.isEmpty()) return {};

  // Accurate Vision requests provide word-level boxes. Both NSRange and
  // QString count UTF-16 code units, including for non-BMP characters.
  static const QRegularExpression token(QStringLiteral("\\S+"), QRegularExpression::UseUnicodePropertiesOption);
  auto matches = token.globalMatch(text);
  Line words;
  while (matches.hasNext()) {
    const auto match = matches.next();
    const NSRange range = NSMakeRange(match.capturedStart(), match.capturedLength());
    VNRectangleObservation* box = [candidate boundingBoxForRange:range error:nil];
    const auto bounds = box ? pixelBounds(box.boundingBox, size) : QRectF();
    // Some models can only locate the complete line. Preserve all its text.
    if (bounds.isEmpty()) return {Word{text.trimmed(), lineBounds}};
    words.append(Word{match.captured(), bounds});
  }
  return words;
}

}  // namespace

QStringList availableLanguages() {
  @autoreleasepool {
    VNRecognizeTextRequest* request = [[VNRecognizeTextRequest alloc] init];
    request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
    QStringList languages;
    for (NSString* tag in [request supportedRecognitionLanguagesAndReturnError:nil])
      languages.append(QString::fromNSString(tag));
    return languages;
  }
}

Result recognize(const QImage& image, const QString& language) {
  @autoreleasepool {
    VNRecognizeTextRequest* request = [[VNRecognizeTextRequest alloc] init];
    request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
    if (!language.isEmpty()) {
      request.recognitionLanguages = @[ language.toNSString() ];
    } else if (@available(macOS 13.0, *)) {
      request.automaticallyDetectsLanguage = YES;
    } else {
      request.recognitionLanguages = @[ @"zh-Hans", @"en-US" ];
    }

    CGImageRef pixels = image.toCGImage();
    if (!pixels)
      return {{}, QCoreApplication::translate("OcrEngine", "Could not prepare the image for text recognition.")};
    VNImageRequestHandler* handler = [[VNImageRequestHandler alloc] initWithCGImage:pixels options:@{}];
    NSError* error = nil;
    const bool ok = [handler performRequests:@[ request ] error:&error];
    CGImageRelease(pixels);
    if (!ok)
      return {{}, error ? QString::fromNSString(error.localizedDescription)
                        : QCoreApplication::translate("OcrEngine", "Vision could not recognize text in this image.")};

    Result result;
    for (VNRecognizedTextObservation* observation in request.results) {
      const auto line = wordsForObservation(observation, image.size());
      if (!line.isEmpty()) result.lines.append(line);
    }
    return result;
  }
}

}  // namespace Ocr
