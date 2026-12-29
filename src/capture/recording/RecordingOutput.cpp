#include "RecordingOutput.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>

extern "C" {
#include <libavformat/avformat.h>
}

namespace {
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
