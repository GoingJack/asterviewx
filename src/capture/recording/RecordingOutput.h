#pragma once

#include <QString>
#include <QTemporaryDir>

#include <memory>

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
