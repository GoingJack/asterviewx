#pragma once

#include "OcrLayout.h"

#include <QThread>

// One immutable image snapshot per run. Only read the output after finished().
class OcrJob final : public QThread {
 public:
  OcrJob(const QImage& image, int rotation, const QRect& region, const QString& language);
  ~OcrJob() override;

  QStringList languages;
  Ocr::Layout layout;
  QString error;

 protected:
  void run() override;

 private:
  Ocr::Result recognizeArea(const QRect& area, qreal scale) const;

  QImage image_;
  int rotation_;
  QRect region_;
  QString language_;
};
