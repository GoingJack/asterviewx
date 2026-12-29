#pragma once

#include <QString>

namespace MediaTypes {
// The same extensions drive import, drag-and-drop and file dialog filters.
bool isVideo(const QString& path);
bool isImage(const QString& path);
bool isAudio(const QString& path);
bool isSubtitle(const QString& path);
QString videoPatterns();
QString imagePatterns();
QString audioPatterns();
QString subtitlePatterns();
}  // namespace MediaTypes
