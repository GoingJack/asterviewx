#include "VideoFrame.h"

extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/mem.h>
#include <libswscale/swscale.h>
}

namespace {
// SIMD converters can write a whole vector at the right edge. In particular
// swscale can write 128 pixels for a 122 px preview.
constexpr unsigned alignedStride(unsigned bytes) { return (bytes + 63u) & ~63u; }
}  // namespace

void VideoFrame::PlaneDeleter::operator()(std::uint8_t* data) const { av_free(data); }

bool VideoFrame::allocate(unsigned width, unsigned height) {
  if (((width | height) & 1U) || av_image_check_size(width, height, 0, nullptr) < 0) return false;
  // libVLC and the preview decoder share the same I420 layout. Keep the
  // displayed dimensions separate from the padded storage on every plane.
  for (int i = 0; i < 3; ++i) {
    pitches[i] = alignedStride(i ? width / 2 : width);
    lines[i] = ((i ? height / 2 : height) + 31u) & ~31u;
    planes[i].reset(static_cast<uint8_t*>(av_mallocz(size_t(pitches[i]) * lines[i])));
    if (!planes[i]) return false;
  }
  size = QSize(int(width), int(height));
  return true;
}

QImage VideoFrame::toImage() const {
  if (size.isEmpty()) return {};
  const uint8_t* planesIn[4]{};
  int stridesIn[4]{};
  for (int i = 0; i < 3; ++i) {
    if (!planes[i]) return {};
    planesIn[i] = planes[i].get();
    stridesIn[i] = static_cast<int>(pitches[i]);
  }
  const int stride = int(alignedStride(size.width() * 4u));
  auto* pixels = static_cast<uchar*>(av_mallocz(size_t(stride) * size.height()));
  if (!pixels) return {};
  QImage image(pixels, size.width(), size.height(), stride, QImage::Format_RGB32, av_free, pixels);
  if (image.isNull()) {
    av_free(pixels);
    return {};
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
