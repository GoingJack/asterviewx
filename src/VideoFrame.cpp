#include "VideoFrame.h"

extern "C" {
#include <libswscale/swscale.h>
}

QImage VideoFrame::toImage() const {
  if (size.isEmpty()) return {};
  QImage image(size, QImage::Format_RGB32);
  if (image.isNull()) return {};
  const uint8_t* planesIn[4]{};
  int stridesIn[4]{};
  for (int i = 0; i < 3; ++i) {
    if (planes[i].isEmpty()) return {};
    planesIn[i] = reinterpret_cast<const uint8_t*>(planes[i].constData());
    stridesIn[i] = static_cast<int>(pitches[i]);
  }
  uint8_t* output[4] = {image.bits()};
  int stridesOut[4] = {static_cast<int>(image.bytesPerLine())};
  auto* scaler =
      sws_getContext(size.width(), size.height(), AV_PIX_FMT_YUV420P, size.width(), size.height(),
                     AV_PIX_FMT_RGB32, SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (!scaler) return {};
  const int* coefficients = sws_getCoefficients(SWS_CS_ITU709);
  sws_setColorspaceDetails(scaler, coefficients, 0, coefficients, 1, 0, 1 << 16, 1 << 16);
  const int rows = sws_scale(scaler, planesIn, stridesIn, 0, size.height(), output, stridesOut);
  sws_freeContext(scaler);
  return rows == size.height() ? image : QImage();
}
