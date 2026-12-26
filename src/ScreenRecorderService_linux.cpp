#include "ScreenCaptureSource.h"

#include <QGuiApplication>
#include <QPainter>
#include <QScreen>
#include <QThread>

#include <pulse/pulseaudio.h>
#include <xcb/xcb.h>
#include <xcb/xfixes.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {

struct PulseInput {
  pa_stream* stream = nullptr;
  AudioBlock::Input input = AudioBlock::System;
  qint64 next = 0;
};

// One non-blocking PulseAudio main loop handles both sources. PipeWire's
// PulseAudio service exposes the same default source and monitor names.
class PulseAudio {
 public:
  QString open(const ScreenRecordOptions& options) {
    if (!options.hasAudio()) return {};
    loop_ = pa_mainloop_new();
    if (!loop_) return unavailable();
    context_ = pa_context_new(pa_mainloop_get_api(loop_), "AsterViewX");
    if (!context_ || pa_context_connect(context_, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0)
      return unavailable();
    const auto timeout = captureTimeUs() + 5000000;
    while (pa_context_get_state(context_) != PA_CONTEXT_READY) {
      if (!PA_CONTEXT_IS_GOOD(pa_context_get_state(context_)) || !iterate(timeout))
        return unavailable();
    }
    const pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, 48000, 2};
    pa_buffer_attr attr{uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(-1),
                        uint32_t(pa_usec_to_bytes(20000, &spec))};
    for (auto& device : inputs_) {
      const bool mic = device.input == AudioBlock::Microphone;
      if (!(mic ? options.microphone : options.systemAudio)) continue;
      device.stream = pa_stream_new(context_, mic ? "Microphone" : "System audio", &spec, nullptr);
      const auto flags = pa_stream_flags_t(PA_STREAM_ADJUST_LATENCY | PA_STREAM_AUTO_TIMING_UPDATE |
                                           PA_STREAM_INTERPOLATE_TIMING);
      if (!device.stream ||
          pa_stream_connect_record(device.stream, mic ? "@DEFAULT_SOURCE@" : "@DEFAULT_MONITOR@",
                                   &attr, flags) < 0)
        return unavailable();
      while (pa_stream_get_state(device.stream) != PA_STREAM_READY) {
        if (!PA_STREAM_IS_GOOD(pa_stream_get_state(device.stream)) || !iterate(timeout))
          return unavailable();
      }
    }
    return {};
  }

  QString poll(std::vector<AudioBlock>& output) {
    if (!loop_) return {};
    for (int i = 0; i < 16; ++i) {
      const int events = pa_mainloop_iterate(loop_, false, nullptr);
      if (events < 0 || pa_context_get_state(context_) != PA_CONTEXT_READY) return unavailable();
      if (!events) break;
    }
    for (auto& source : inputs_) {
      if (!source.stream) continue;
      if (pa_stream_get_state(source.stream) != PA_STREAM_READY) return unavailable();
      auto count = pa_stream_readable_size(source.stream);
      if (count == size_t(-1)) return unavailable();
      if (!count) continue;
      pa_usec_t latency = 0;
      int negative = 0;
      if (pa_stream_get_latency(source.stream, &latency, &negative) < 0 || negative)
        latency = count * 1000000 / (2 * sizeof(float) * 48000);
      const qint64 stamp = captureTimeUs() - qint64(latency);
      if (!source.next || std::abs(source.next - stamp) > 30000) source.next = stamp;
      while (count) {
        const void* data = nullptr;
        size_t bytes = 0;
        if (pa_stream_peek(source.stream, &data, &bytes) < 0) return unavailable();
        if (!bytes) break;
        const size_t frames = bytes / (sizeof(float) * 2);
        if (data && frames) {
          AudioBlock block;
          block.input = source.input;
          block.startUs = source.next;
          block.sampleRate = 48000;
          block.stereo.resize(frames * 2);
          std::memcpy(block.stereo.data(), data, frames * 2 * sizeof(float));
          output.push_back(std::move(block));
        }
        source.next += (frames * 1000000 + 24000) / 48000;
        count -= std::min(bytes, count);
        if (pa_stream_drop(source.stream) < 0) return unavailable();
      }
    }
    return {};
  }

  void close() {
    for (auto& device : inputs_) {
      if (device.stream) {
        pa_stream_disconnect(device.stream);
        pa_stream_unref(device.stream);
        device.stream = nullptr;
      }
    }
    if (context_) {
      pa_context_disconnect(context_);
      pa_context_unref(context_);
      context_ = nullptr;
    }
    if (loop_) pa_mainloop_free(loop_);
    loop_ = nullptr;
  }

 private:
  bool iterate(qint64 timeout) {
    if (captureTimeUs() >= timeout || pa_mainloop_iterate(loop_, false, nullptr) < 0) return false;
    QThread::msleep(2);
    return true;
  }
  static QString unavailable() {
    return QObject::tr(
        "Audio input unavailable. Check PulseAudio or PipeWire, or disable audio and retry.");
  }
  pa_mainloop* loop_ = nullptr;
  pa_context* context_ = nullptr;
  PulseInput inputs_[2]{{nullptr, AudioBlock::System}, {nullptr, AudioBlock::Microphone}};
};

class LinuxCapture final : public ScreenCaptureSource {
 public:
  LinuxCapture(QScreen* screen, const QRect& rect, const ScreenRecordOptions& options)
      : options_(options) {
    logicalArea_ = rect;
    geometry_ = screen->geometry();
    pixels_ = screen->size() * screen->devicePixelRatio();
    singleMonitor_ = screen->virtualSiblings().size() == 1;
    // RandR monitors share a root window. Independent X screens have their
    // own root and can have identical logical origins and display names.
    QList<QScreen*> visited;
    int rootIndex = 0;
    for (auto* candidate : QGuiApplication::screens()) {
      if (visited.contains(candidate)) continue;
      const auto siblings = candidate->virtualSiblings();
      if (siblings.contains(screen)) {
        rootIndex_ = rootIndex;
        break;
      }
      visited.append(siblings);
      ++rootIndex;
    }
    checkPermission(&error_);
  }

  QString open() override {
    if (!error_.isEmpty()) return error_;
    int screen = 0;
    display_ = xcb_connect(nullptr, &screen);
    if (!display_ || xcb_connection_has_error(display_)) return displayError();
    auto screens = xcb_setup_roots_iterator(xcb_get_setup(display_));
    if (screens.rem > 1 && rootIndex_ >= 0 && rootIndex_ < screens.rem)
      screen = (screen + rootIndex_) % screens.rem;
    for (; screen > 0 && screens.rem; --screen) xcb_screen_next(&screens);
    if (!screens.rem) return displayError();
    const auto* root = screens.data;
    // Rounding back from Qt's logical size can lose the last two pixels
    // after even alignment. Use the X server's exact physical dimensions
    // for a single monitor. Never expand a crop to another RandR monitor.
    const QSize rootSize(root->width_in_pixels, root->height_in_pixels);
    if (singleMonitor_ && geometry_.topLeft().isNull() &&
        qAbs(pixels_.width() - rootSize.width()) <= 2 &&
        qAbs(pixels_.height() - rootSize.height()) <= 2)
      pixels_ = rootSize;
    crop_ = physicalArea(logicalArea_, geometry_.size(), pixels_);
    crop_.translate(geometry_.topLeft());
    if (crop_.isEmpty() ||
        !QRect(0, 0, root->width_in_pixels, root->height_in_pixels).contains(crop_))
      return displayError();
    if (root->root_depth != 24 && root->root_depth != 32)
      return QObject::tr("Select a 24 or 32 bit X11 screen to record.");
    root_ = root->root;
    if (options_.showCursor) {
      const auto* extension = xcb_get_extension_data(display_, &xcb_xfixes_id);
      if (extension && extension->present) {
        auto* version = xcb_xfixes_query_version_reply(
            display_, xcb_xfixes_query_version(display_, 4, 0), nullptr);
        cursor_ = version != nullptr;
        std::free(version);
      }
    }
    return audio_.open(options_);
  }

  QString poll(QImage& image, std::vector<AudioBlock>& blocks) override {
    const QString audioError = audio_.poll(blocks);
    if (!audioError.isEmpty()) return audioError;
    const qint64 now = captureTimeUs();
    if (now < next_) return {};
    const int interval = 1000000 / options_.frameRate();
    next_ = std::max(next_ + interval, now + interval / 2);
    const auto cookie = xcb_get_image(display_, XCB_IMAGE_FORMAT_Z_PIXMAP, root_, crop_.left(),
                                      crop_.top(), crop_.width(), crop_.height(), ~0u);
    auto* pixels = xcb_get_image_reply(display_, cookie, nullptr);
    if (!pixels) return displayError();
    if (xcb_get_image_data_length(pixels) == qint64(crop_.width()) * crop_.height() * 4)
      image =
          QImage(xcb_get_image_data(pixels), crop_.width(), crop_.height(), QImage::Format_RGB32)
              .copy();
    std::free(pixels);
    if (image.isNull()) return displayError();
    if (cursor_) {
      auto* mouse = xcb_xfixes_get_cursor_image_reply(
          display_, xcb_xfixes_get_cursor_image(display_), nullptr);
      if (mouse) {
        const QPoint position(mouse->x - mouse->xhot, mouse->y - mouse->yhot);
        const auto* data =
            reinterpret_cast<const uchar*>(xcb_xfixes_get_cursor_image_cursor_image(mouse));
        QPainter painter(&image);
        painter.drawImage(position - crop_.topLeft(), QImage(data, mouse->width, mouse->height,
                                                             QImage::Format_ARGB32_Premultiplied));
        std::free(mouse);
      }
    }
    return {};
  }

  void close() override {
    audio_.close();
    if (display_) xcb_disconnect(display_);
    display_ = nullptr;
  }

 private:
  static QString displayError() {
    return QObject::tr(
        "Unable to read the selected X11 display. Check the display and its resolution.");
  }
  ScreenRecordOptions options_;
  QRect logicalArea_, geometry_, crop_;
  QSize pixels_;
  bool singleMonitor_ = false;
  QString error_;
  PulseAudio audio_;
  xcb_connection_t* display_ = nullptr;
  int rootIndex_ = -1;
  xcb_window_t root_ = 0;
  qint64 next_ = 0;
  bool cursor_ = false;
};

}  // namespace

bool ScreenCaptureSource::checkPermission(QString* error) {
  if (QGuiApplication::platformName() == "xcb" &&
      qEnvironmentVariable("XDG_SESSION_TYPE") != "wayland")
    return true;
  if (error) *error = QObject::tr("Recording requires an X11 desktop session on Linux.");
  return false;
}

std::unique_ptr<ScreenCaptureSource> ScreenCaptureSource::create(QScreen* screen, const QRect& area,
                                                                 const ScreenRecordOptions& options,
                                                                 WId, WId) {
  return std::make_unique<LinuxCapture>(screen, area, options);
}
