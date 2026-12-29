#pragma once

#include <QImage>
#include <QString>
#include <QTemporaryDir>

#include <memory>

class QIODevice;

namespace MediaFiles {

// An empty result means success. The destination must never be opened for
// in-place writes, even when the filesystem does not support a temporary file.
QString copyDevice(QIODevice& input, const QString& destination);
QString copyOriginal(const QString& source, const QString& destination);
QString writeText(const QString& text, const QString& destination, const QString& original = {});
QString writeImage(const QImage& image, const QString& destination, const QString& original = {});
QString imageFilter();
QString imageDestination(QString path, const QString& selectedFilter);
bool sameFile(const QString& first, const QString& second);

// Use a .part suffix in a private sibling directory, including on Windows
// where recursive folder scans may enter directories beginning with a dot.
class RecordingOutput {
 public:
  QString prepare(const QString& destination);
  QString workingPath() const;
  QString destination() const { return destination_; }
  QString publish(bool audioExpected);
  void discard();

 private:
  QString destination_;
  std::unique_ptr<QTemporaryDir> staging_;
};

}  // namespace MediaFiles
