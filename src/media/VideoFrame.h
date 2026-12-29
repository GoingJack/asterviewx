#pragma once

#include <QMetaType>
#include <QImage>
#include <QSize>

#include <cstdint>

#include <array>
#include <memory>

struct VideoFrame {
  struct PlaneDeleter {
    void operator()(std::uint8_t* data) const;
  };
  std::uint64_t generation = 0;
  qint64 presentationUs = -1;
  QSize size;
  QImage toImage() const;
  std::array<std::unique_ptr<std::uint8_t[], PlaneDeleter>, 3> planes;
  std::array<unsigned, 3> pitches{};
  std::array<unsigned, 3> lines{};

  bool allocate(unsigned width, unsigned height);
};

using VideoFramePtr = std::shared_ptr<const VideoFrame>;
Q_DECLARE_METATYPE(VideoFramePtr)
