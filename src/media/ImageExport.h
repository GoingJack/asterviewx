#pragma once

#include <QString>

class QImage;

namespace ImageExport {
QString write(const QImage& image, const QString& destination, const QString& original = {});
QString filter();
QString destination(QString path, const QString& selectedFilter);
}  // namespace ImageExport
