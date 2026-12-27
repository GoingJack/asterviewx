#include "MediaFiles.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QObject>
#include <QSaveFile>

#include <filesystem>

extern "C" {
#include <libavformat/avformat.h>
}

namespace {
namespace fs = std::filesystem;

fs::path nativePath(const QString& path) {
#ifdef Q_OS_WIN
  return fs::path(path.toStdWString());
#else
  return fs::path(QFile::encodeName(path).constData());
#endif
}

QString samePathError() {
  return QObject::tr("Choose a different file. The original cannot be overwritten.");
}

QString validateRecording(const QString& path, bool audioExpected) {
  if (path.endsWith(".gif.part", Qt::CaseInsensitive)) {
    // FFmpeg can recover the first frames of a truncated GIF. Only a fully
    // closed stream has the mandatory trailer after the final image.
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 14 || !file.seek(file.size() - 1) ||
        file.read(1) != ";")
      return QObject::tr("The GIF file was not finalized.");
  }
  AVFormatContext* file = nullptr;
  const QByteArray name = path.toUtf8();
  bool valid = avformat_open_input(&file, name.constData(), nullptr, nullptr) >= 0 &&
               avformat_find_stream_info(file, nullptr) >= 0;
  if (valid) {
    const int video = av_find_best_stream(file, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    const int audio = av_find_best_stream(file, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    valid = video >= 0 && file->streams[video]->codecpar->width > 0 &&
            file->streams[video]->codecpar->height > 0 && (!audioExpected || audio >= 0);
    // Stream headers alone are insufficient after an interrupted write.
    AVPacket* packet = av_packet_alloc();
    bool hasVideo = false, hasAudio = !audioExpected;
    while (valid && packet && av_read_frame(file, packet) >= 0) {
      hasVideo |= packet->stream_index == video && packet->size > 0;
      hasAudio |= packet->stream_index == audio && packet->size > 0;
      av_packet_unref(packet);
      if (hasVideo && hasAudio) break;
    }
    av_packet_free(&packet);
    valid = valid && hasVideo && hasAudio;
  }
  avformat_close_input(&file);
  return valid ? QString() : QObject::tr("The recording is incomplete or cannot be read.");
}
}  // namespace

namespace MediaFiles {

bool sameFile(const QString& first, const QString& second) {
  if (first.isEmpty() || second.isEmpty()) return false;
  if (QFileInfo(first) == QFileInfo(second)) return true;
  // Also detect hard links and differently spelled names for the same file.
  std::error_code ec;
  return fs::equivalent(nativePath(first), nativePath(second), ec);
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
  if (sameFile(source, destination)) return samePathError();
  QFile input(source);
  if (!input.open(QIODevice::ReadOnly)) return input.errorString();
  return copyDevice(input, destination);
}

QString writeText(const QString& text, const QString& destination, const QString& original) {
  if (sameFile(original, destination)) return samePathError();
  if (QFileInfo(destination).suffix().compare("txt", Qt::CaseInsensitive) != 0)
    return QObject::tr("Choose a .txt filename.");
  QBuffer input;
  input.setData(text.toUtf8());
  input.open(QIODevice::ReadOnly);
  return copyDevice(input, destination);
}

QString writeImage(const QImage& image, const QString& destination, const QString& original) {
  if (image.isNull()) return QObject::tr("No image is available.");
  if (sameFile(original, destination)) return samePathError();
  QByteArray format = QFileInfo(destination).suffix().toLower().toLatin1();
  if (format == "jpg") format = "jpeg";
  if (format != "png" && format != "jpeg" && format != "bmp" && format != "webp")
    return QObject::tr("Choose a PNG, JPEG, BMP or WebP filename.");
  QSaveFile output(destination);
  output.setDirectWriteFallback(false);
  if (!output.open(QIODevice::WriteOnly)) return output.errorString();
  QImageWriter writer(&output, format);
  if (!writer.write(image)) return writer.errorString();
  if (!output.commit()) return output.errorString();
  return {};
}

QString imageFilter() {
  QString filter = QObject::tr("PNG (*.png);;JPEG (*.jpg *.jpeg);;Bitmap (*.bmp)");
  if (QImageWriter::supportedImageFormats().contains("webp"))
    filter += QObject::tr(";;WebP (*.webp)");
  return filter;
}

QString imageDestination(QString path, const QString& selectedFilter) {
  if (!path.isEmpty() && QFileInfo(path).suffix().isEmpty()) {
    const int start = selectedFilter.indexOf("*.");
    path += start < 0 ? QStringLiteral(".png")
                      : selectedFilter.mid(start + 1).section(' ', 0, 0).section(')', 0, 0);
  }
  return path;
}

QString RecordingOutput::prepare(const QString& destination) {
  discard();
  const QFileInfo target(destination);
  if (target.exists() || target.isSymLink())
    return QObject::tr("A file with this recording name already exists.");
  if (!QDir().mkpath(target.absolutePath()))
    return QObject::tr("Unable to create the recording directory.");
  staging_ = std::make_unique<QTemporaryDir>(
      target.absoluteDir().filePath(QStringLiteral(".asterviewx-XXXXXX")));
  if (!staging_->isValid()) return staging_->errorString();
  destination_ = target.absoluteFilePath();
  return {};
}

QString RecordingOutput::workingPath() const {
  if (!staging_ || !staging_->isValid()) return {};
  return staging_->filePath(
      QStringLiteral("capture.%1.part").arg(QFileInfo(destination_).suffix()));
}

QString RecordingOutput::publish(bool audioExpected) {
  const QString file = workingPath();
  if (file.isEmpty() || !QFileInfo(file).isFile()) return QObject::tr("No recording was written.");
  const QString error = validateRecording(file, audioExpected);
  if (!error.isEmpty()) return error;
  QFile recording(file);
  if (!recording.rename(destination_)) {
    // A different process may have created the chosen name while recording.
    // Keep the finalized file for recovery without exposing it to scanners.
    staging_->setAutoRemove(false);
    return QObject::tr("Unable to save the recording. %1\nThe complete file is at %2")
        .arg(recording.errorString(), QDir::toNativeSeparators(file));
  }
  staging_.reset();
  return {};
}

void RecordingOutput::discard() {
  staging_.reset();
  destination_.clear();
}
}  // namespace MediaFiles
