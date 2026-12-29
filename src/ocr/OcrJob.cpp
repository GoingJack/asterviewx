#include "OcrJob.h"

#include "app/settings/AppSettings.h"

#include <QCoreApplication>
#include <QPainter>

#include <algorithm>
#include <utility>

namespace {
Qt::GlobalColor matte(const QImage& image, const QRect& source) {
  if (!image.hasAlphaChannel()) return Qt::white;
  // White captions and black lettering are both common in transparent PNGs.
  // Sample visible pixels of the actual crop before flattening the alpha channel.
  int light = 0, dark = 0;
  bool transparent = false;
  for (int y = source.top(); y <= source.bottom(); y += qMax(1, source.height() / 160)) {
    for (int x = source.left(); x <= source.right(); x += qMax(1, source.width() / 160)) {
      const auto color = image.pixelColor(x, y);
      if (color.alpha() < 64) {
        transparent = true;
        continue;
      }
      if (qGray(color.rgb()) > 160) ++light;
      else ++dark;
    }
  }
  return transparent && light > dark ? Qt::black : Qt::white;
}
}  // namespace

OcrJob::OcrJob(const QImage& image, int rotation, const QRect& region, const QString& language)
    : QThread(QCoreApplication::instance()), image_(image), rotation_(rotation),
      region_(region), language_(language) {
#ifdef Q_OS_WIN
  preference_ = AppSettings::savedOcrEngine();
#endif
  setObjectName(QStringLiteral("ocrJob"));
  // Closing a preview must not block the UI or delete a running QThread.
  // The application owns the worker until it finishes, including during exit.
  connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
          this, &QThread::requestInterruption);
}

OcrJob::~OcrJob() {
  requestInterruption();
  wait();
}

void OcrJob::run() {
  if (isInterruptionRequested() || image_.isNull() || region_.isEmpty()) return;
#ifdef Q_OS_WIN
  const auto result = engines.run(preference_, language_, [this](Ocr::Recognizer fn, const QString& tag) {
    return recognizePage(fn, tag);
  });
  languages = engines.languages;
#else
  languages = Ocr::availableLanguages();
  if (isInterruptionRequested()) return;
  const auto result = recognizePage(Ocr::recognize, language_);
#endif
  if (isInterruptionRequested()) return;
  error = result.error;
  if (error.isEmpty()) layout = Ocr::Layout(result.lines);
}

Ocr::Result OcrJob::recognizePage(Ocr::Recognizer recognize, const QString& language) const {
  // Fit ordinary images in one pass. Shrinking an entire scrolling screenshot
  // to the same limit would reduce small print to just a few pixels.
  constexpr int maxSide = 3960;
  constexpr int overlap = 96;
  constexpr int maxStrips = 16;
  const int height = region_.height();
  const int width = region_.width();
  const bool scroll = height > maxSide && height / 2 >= width;
  const int reference = scroll ? width : qMax(width, height);
  qreal scale = reference > maxSide ? qreal(maxSide) / reference
                                    : std::clamp(2000.0 / reference, 1.0, 2.0);
  if (!scroll) return recognizeArea(region_, scale, recognize, language);

  // Bound both the pixel buffer and the number of engine calls. Neighboring
  // strips share context so a line on the boundary is never cut in half.
  const int strip = qMax(int(maxSide / scale) - 2 * overlap, 1 + (height - 1) / maxStrips);
  scale = qMin(scale, qreal(maxSide) / (strip + 2 * overlap));
  QVector<Ocr::Line> lines;
  qreal first = region_.top();
  for (int offset = 0; offset < height; offset += strip) {
    if (isInterruptionRequested()) return {};
    const int start = qMax(0, offset - overlap);
    const int end = qMin(height, offset + strip + overlap);
    const QRect area(region_.x(), region_.y() + start, width, end - start);
    auto result = recognizeArea(area, scale, recognize, language);
    if (isInterruptionRequested()) return {};
    if (!result.error.isEmpty()) return result;

    // Move the join past a line crossing it, tolerating slightly different
    // boxes in the two scans. Repeated text at distinct positions is valid.
    const int join = region_.y() + qMin(height, offset + strip);
    qreal last = join;
    QVector<qreal> centers;
    for (const auto& line : result.lines) {
      QRectF bounds;
      for (const auto& word : line) bounds |= word.bounds;
      centers.append(bounds.center().y());
      if (bounds.top() <= join && bounds.bottom() > join && bounds.bottom() < join + overlap)
        last = qMax(last, bounds.bottom());
    }
    for (int i = 0; i < result.lines.size(); ++i) {
      if (centers[i] >= first && centers[i] < last) lines.append(std::move(result.lines[i]));
    }
    first = last;
  }
  return {std::move(lines), {}};
}

Ocr::Result OcrJob::recognizeArea(const QRect& area, qreal scale, Ocr::Recognizer recognize,
                                 const QString& language) const {
  // Area coordinates follow the displayed orientation, before viewer zoom.
  constexpr int margin = 12;
  const QSize size = (area.size() * scale).expandedTo(QSize(1, 1));
  QImage input(size + QSize(margin * 2, margin * 2), QImage::Format_RGB32);
  if (input.isNull())
    return {{}, QCoreApplication::translate("OcrEngine", "Could not prepare the image for text recognition.")};
  const auto transform = QImage::trueMatrix(QTransform().rotate(rotation_),
                                            image_.width(), image_.height());
  const auto source = transform.inverted().mapRect(area).intersected(image_.rect());
  input.fill(matte(image_, source));
  {
    QPainter painter(&input);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.translate(input.width() * 0.5, input.height() * 0.5);
    painter.rotate(rotation_);
    const QSize dest = rotation_ % 180 ? size.transposed() : size;
    painter.drawImage(QRectF(-dest.width() * 0.5, -dest.height() * 0.5,
                             dest.width(), dest.height()), image_, source);
  }
  if (isInterruptionRequested()) return {};
  auto result = recognize(input, language);
  if (isInterruptionRequested()) return {};
  QTransform toPage;
  toPage.translate(area.x(), area.y())
      .scale(qreal(area.width()) / size.width(), qreal(area.height()) / size.height())
      .translate(-margin, -margin);
  for (auto& line : result.lines)
    for (auto& word : line)
      word.bounds = toPage.mapRect(word.bounds).intersected(QRectF(area));
  return result;
}
