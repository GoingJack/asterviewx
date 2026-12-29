#pragma once

#include "OcrLayout.h"
#ifdef Q_OS_WIN
#include "OcrEngine_win.h"
#endif

#include <QThread>

// One immutable image snapshot per run. Only read the output after finished().
class OcrJob final : public QThread {
 public:
  OcrJob(const QImage& image, int rotation, const QRect& region, const QString& language);
  ~OcrJob() override;

  QStringList languages;
  Ocr::Layout layout;
  QString error;
#ifdef Q_OS_WIN
  Ocr::WindowsOcr engines;
#endif

 protected:
  void run() override;

 private:
  Ocr::Result recognizePage(Ocr::Recognizer recognize, const QString& language) const;
  Ocr::Result recognizeArea(const QRect& area, qreal scale, Ocr::Recognizer recognize,
                            const QString& language) const;

  QImage image_;
  int rotation_;
  QRect region_;
  QString language_;
#ifdef Q_OS_WIN
  Ocr::Engine preference_;
#endif
};
