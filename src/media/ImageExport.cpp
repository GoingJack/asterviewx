#include "ImageExport.h"

#include "base/FileUtils.h"

#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QObject>
#include <QSaveFile>

namespace ImageExport {

QString write(const QImage& image, const QString& destination, const QString& original) {
  if (image.isNull()) return QObject::tr("No image is available.");
  if (const auto error = FileUtils::checkDestination(original, destination); !error.isEmpty())
    return error;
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

QString filter() {
  QString filter = QObject::tr("PNG (*.png);;JPEG (*.jpg *.jpeg);;Bitmap (*.bmp)");
  if (QImageWriter::supportedImageFormats().contains("webp"))
    filter += QObject::tr(";;WebP (*.webp)");
  return filter;
}

QString destination(QString path, const QString& selectedFilter) {
  if (!path.isEmpty() && QFileInfo(path).suffix().isEmpty()) {
    const int start = selectedFilter.indexOf("*.");
    path += start < 0 ? QStringLiteral(".png")
                      : selectedFilter.mid(start + 1).section(' ', 0, 0).section(')', 0, 0);
  }
  return path;
}

}  // namespace ImageExport
