#include "FileUtils.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QSaveFile>

#include <filesystem>

namespace {
namespace fs = std::filesystem;

fs::path nativePath(const QString& path) {
#ifdef Q_OS_WIN
  return fs::path(path.toStdWString());
#else
  return fs::path(QFile::encodeName(path).constData());
#endif
}
}  // namespace

namespace FileUtils {

QString normalizedPath(const QString& path) {
  const QFileInfo info(path);
  const QString canonical = info.canonicalFilePath();
  return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

bool sameFile(const QString& first, const QString& second) {
  if (first.isEmpty() || second.isEmpty()) return false;
  if (QFileInfo(first) == QFileInfo(second)) return true;
  // Also detect hard links and differently spelled names for the same file.
  std::error_code ec;
  return fs::equivalent(nativePath(first), nativePath(second), ec);
}

QString checkDestination(const QString& original, const QString& destination) {
  if (sameFile(original, destination))
    return QObject::tr("Choose a different file. The original cannot be overwritten.");
  return {};
}

QString copyDevice(QIODevice& input, const QString& destination) {
  QSaveFile output(destination);
  output.setDirectWriteFallback(false);
  if (!output.open(QIODevice::WriteOnly)) return output.errorString();
  QByteArray chunk(1024 * 1024, Qt::Uninitialized);
  const qint64 expected = input.isSequential() ? -1 : input.size() - input.pos();
  qint64 total = 0;
  for (;;) {
    const qint64 n = input.read(chunk.data(), chunk.size());
    if (n < 0) return input.errorString();
    if (!n) break;
    if (output.write(chunk.constData(), n) != n) return output.errorString();
    total += n;
  }
  if (expected >= 0 && total != expected)
    return QObject::tr("The source changed during the copy. Please try again.");
  if (!output.commit()) return output.errorString();
  return {};
}

QString copyOriginal(const QString& source, const QString& destination) {
  if (const auto error = checkDestination(source, destination); !error.isEmpty()) return error;
  QFile input(source);
  if (!input.open(QIODevice::ReadOnly)) return input.errorString();
  return copyDevice(input, destination);
}

QString writeText(const QString& text, const QString& destination, const QString& original) {
  if (const auto error = checkDestination(original, destination); !error.isEmpty()) return error;
  if (QFileInfo(destination).suffix().compare("txt", Qt::CaseInsensitive) != 0)
    return QObject::tr("Choose a .txt filename.");
  QBuffer input;
  input.setData(text.toUtf8());
  input.open(QIODevice::ReadOnly);
  return copyDevice(input, destination);
}

}  // namespace FileUtils
