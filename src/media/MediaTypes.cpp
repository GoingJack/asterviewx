#include "MediaTypes.h"

#include <QFileInfo>
#include <QStringList>

namespace {
const QStringList video = {"mp4", "mkv", "mov", "avi", "webm", "flv",
                           "m4v", "ts", "mts", "mpeg", "mpg", "wmv"};
const QStringList image = {"jpg", "jpeg", "png", "gif", "bmp", "webp", "tif", "tiff", "heic", "heif"};
const QStringList audio = {"mp3", "wav", "m4a", "aac", "flac", "ogg", "opus",
                           "wma", "aiff", "aif", "amr", "ape", "mka", "ac3", "caf"};
const QStringList subtitle = {"srt", "ass", "ssa", "vtt", "sub", "idx"};

bool matches(const QStringList& extensions, const QString& path) {
  return extensions.contains(QFileInfo(path).suffix(), Qt::CaseInsensitive);
}

QString patterns(const QStringList& extensions) {
  return "*." + extensions.join(" *.");
}
}  // namespace

namespace MediaTypes {
bool isVideo(const QString& path) { return matches(video, path); }
bool isImage(const QString& path) { return matches(image, path); }
bool isAudio(const QString& path) { return matches(audio, path); }
bool isSubtitle(const QString& path) { return matches(subtitle, path); }
QString videoPatterns() { return patterns(video); }
QString imagePatterns() { return patterns(image); }
QString audioPatterns() { return patterns(audio); }
QString subtitlePatterns() { return patterns(subtitle); }
}  // namespace MediaTypes
