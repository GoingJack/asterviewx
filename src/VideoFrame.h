#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QImage>
#include <QSize>

#include <cstdint>

#include <array>
#include <memory>

struct VideoFrame {
  std::uint64_t generation = 0;
  qint64 presentationUs = -1;
  QSize size;
  QImage toImage() const;
  std::array<QByteArray, 3> planes;
  std::array<unsigned, 3> pitches{};
  std::array<unsigned, 3> lines{};

  void allocate(unsigned width,
                unsigned height,
                const unsigned* sourcePitches,
                const unsigned* sourceLines) {
    size = QSize(static_cast<int>(width), static_cast<int>(height));
    for (int i = 0; i < 3; ++i) {
      pitches[i] = sourcePitches[i];
      lines[i] = sourceLines[i];
      planes[i].resize(static_cast<int>(pitches[i] * lines[i]));
    }
  }
};

using VideoFramePtr = std::shared_ptr<const VideoFrame>;
Q_DECLARE_METATYPE(VideoFramePtr)
