#include "OcrTesseract.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QThread>

namespace Ocr::Tesseract {
namespace {

// Tesseract uses model names, while the viewer uses language tags.
constexpr struct {
  const char* model;
  const char* tag;
} languages[] = {
    {"chi_sim", "zh-Hans"}, {"eng", "en"}, {"chi_tra", "zh-Hant"}, {"jpn", "ja"},
    {"kor", "ko"}, {"deu", "de"}, {"fra", "fr"}, {"ita", "it"}, {"spa", "es"},
    {"por", "pt"}, {"nld", "nl"}, {"pol", "pl"}, {"rus", "ru"}, {"ukr", "uk"},
    {"ara", "ar"}, {"hin", "hi"}, {"vie", "vi"}, {"tha", "th"}, {"ind", "id"},
    {"tur", "tr"}, {"swe", "sv"}, {"dan", "da"}, {"nor", "no"}, {"fin", "fi"},
    {"ell", "el"}, {"ces", "cs"}, {"heb", "he"}, {"hun", "hu"}, {"ron", "ro"}};

QString executable() {
#ifdef Q_OS_WIN
  return QCoreApplication::applicationDirPath() + "/ocr/tesseract.exe";
#else
  return QStringLiteral("/usr/bin/tesseract");
#endif
}

// Only image bytes go to the child, never a path taken from the image.
// Keep the Windows working directory next to the executable so even builds
// using narrow argv can open their models under a non-ASCII installation path.
QByteArray run(QStringList args, const QByteArray& input, int timeout, QString& error) {
  QProcess process;
#ifdef Q_OS_WIN
  process.setWorkingDirectory(QFileInfo(executable()).absolutePath());
  args << "--tessdata-dir" << "tessdata";
#endif
  process.start(executable(), args);
  if (!process.waitForStarted(5000)) {
    error = QCoreApplication::translate("OcrEngine", "Cannot start Tesseract. Check the local OCR installation.");
    return {};
  }
  if (!input.isEmpty()) process.write(input);
  process.closeWriteChannel();
  QDeadlineTimer deadline(timeout);
  while (process.state() != QProcess::NotRunning && !process.waitForFinished(200)) {
    if (deadline.hasExpired() || QThread::currentThread()->isInterruptionRequested()) {
      process.kill();
      process.waitForFinished(1000);
      error = QCoreApplication::translate("OcrEngine", "Text recognition stopped. Try a smaller area.");
      return {};
    }
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    error = QCoreApplication::translate("OcrEngine", "Tesseract failed. Check the installed language files.");
    return {};
  }
  return process.readAllStandardOutput();
}

QStringList installedLanguages(QString& error) {
#ifdef Q_OS_WIN
  // The picker also lists fallback models. Don't launch a child process
  // just to fill it when Windows can handle the page.
  Q_UNUSED(error)
  QStringList tags;
  if (!isBundled()) return tags;
  const QDir directory(QFileInfo(executable()).absolutePath() + "/tessdata");
  const auto files = directory.entryInfoList({"*.traineddata"}, QDir::Files | QDir::Readable);
  QStringList models;
  for (const auto& file : files)
    if (file.size() > 0) models.append(file.completeBaseName());
  for (const auto& item : languages)
    if (models.contains(item.model, Qt::CaseInsensitive)) tags.append(item.tag);
  return tags;
#else
  // The worker asks for the picker choices and then recognizes the image.
  // Reuse a successful probe briefly, allowing newly installed models later.
  static thread_local QStringList recent;
  static thread_local QDeadlineTimer expires;
  if (!recent.isEmpty() && !expires.hasExpired()) return recent;
  const auto models = run({"--list-langs"}, {}, 5000, error).replace("\r", "").split('\n');
  recent.clear();
  for (const auto& item : languages) {
    if (models.contains(item.model)) recent.append(item.tag);
  }
  expires.setRemainingTime(5000);
  return recent;
#endif
}

QString modelName(const QString& tag) {
  for (const auto& item : languages) {
    if (tag == item.tag) return item.model;
  }
  return {};
}

Result readWords(const QByteArray& tsv, const QSize& size) {
  Result result;
  if (!tsv.startsWith("level\tpage_num\t")) {
    result.error = QCoreApplication::translate("OcrEngine", "Tesseract failed. Check the installed language files.");
    return result;
  }
  // Level 4 starts a new line, level 5 contains a word and its pixel bounds.
  bool newLine = true;
  for (const auto& row : tsv.split('\n')) {
    if (row.startsWith("4\t")) newLine = true;
    if (!row.startsWith("5\t")) continue;
    const auto cells = row.split('\t');
    if (cells.size() < 12) continue;
    const auto text = QString::fromUtf8(cells[11]).trimmed();
    QRectF box(cells[6].toInt(), cells[7].toInt(), cells[8].toInt(), cells[9].toInt());
    box = box.intersected(QRectF(QPointF(), size));
    if (text.isEmpty() || box.isEmpty()) continue;
    if (newLine) result.lines.append(Line{});
    result.lines.last().append(Word{text, box});
    newLine = false;
  }
  return result;
}

}  // namespace

#ifdef Q_OS_WIN
bool isBundled() { return QFileInfo(executable()).isFile(); }
#endif

QStringList availableLanguages() {
  QString error;
  return installedLanguages(error);
}

Result recognize(const QImage& image, const QString& language) {
  QString error;
  const auto installed = installedLanguages(error);
  if (!error.isEmpty()) return {{}, error};
  if (installed.isEmpty() || (!language.isEmpty() && !installed.contains(language)))
    return {{}, QCoreApplication::translate("OcrEngine", "Install Tesseract language files for the selected language.")};
  QString model = modelName(language.isEmpty() ? installed.first() : language);
  if (language.isEmpty() && model == "chi_sim" && installed.contains("en")) model += "+eng";

  QBuffer pixels;
  pixels.open(QIODevice::WriteOnly);
#ifdef Q_OS_WIN
  // Leptonica reads binary PGM without any external image codec libraries.
  const bool encoded = image.convertToFormat(QImage::Format_Grayscale8).save(&pixels, "PGM");
#else
  const bool encoded = image.save(&pixels, "PNG");
#endif
  if (!encoded)
    return {{}, QCoreApplication::translate("OcrEngine", "Could not prepare the image for text recognition.")};

  // Set the TSV option directly so portable installations only need the
  // traineddata files. Retry as a single block for tightly cropped text.
  for (const auto mode : {"3", "6"}) {
    if (QThread::currentThread()->isInterruptionRequested()) return {};
    const auto tsv = run({"stdin", "stdout", "-l", model, "--psm", mode, "-c", "tessedit_create_tsv=1"},
                         pixels.data(), 60000, error);
    if (!error.isEmpty()) return {{}, error};
    Result result = readWords(tsv, image.size());
    if (!result.error.isEmpty() || !result.lines.isEmpty()) return result;
  }
  return {};
}

}  // namespace Ocr::Tesseract

#ifdef Q_OS_LINUX
namespace Ocr {
QStringList availableLanguages() { return Tesseract::availableLanguages(); }
Result recognize(const QImage& image, const QString& language) {
  return Tesseract::recognize(image, language);
}
}  // namespace Ocr
#endif
