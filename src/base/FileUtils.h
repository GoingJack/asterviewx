#pragma once

#include <QString>

class QIODevice;

namespace FileUtils {

QString normalizedPath(const QString& path);
bool sameFile(const QString& first, const QString& second);

// An empty result means success. Never open an original or an existing
// destination for in-place writes, even if a temporary file is unavailable.
QString checkDestination(const QString& original, const QString& destination);
QString copyDevice(QIODevice& input, const QString& destination);
QString copyOriginal(const QString& source, const QString& destination);
QString writeText(const QString& text, const QString& destination, const QString& original = {});

}  // namespace FileUtils
