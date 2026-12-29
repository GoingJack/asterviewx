#include "RecordingWriter.h"

#include "GifEncoder.h"
#include "media/MediaFiles.h"

#include <QObject>
#include <algorithm>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

namespace {

struct Track {
  AVCodecContext* codec = nullptr;
  AVStream* stream = nullptr;
  AVFrame* frame = av_frame_alloc();

  ~Track() {
    av_frame_free(&frame);
    avcodec_free_context(&codec);
  }
};

QString ffError(int result) {
  char text[AV_ERROR_MAX_STRING_SIZE]{};
  av_strerror(result, text, sizeof(text));
  return QString::fromUtf8(text);
}

}  // namespace

struct RecordingWriter::Impl {
  MediaFiles::RecordingOutput output;
  AVFormatContext* format = nullptr;
  AVPacket* packet = av_packet_alloc();
  Track video;
  Track audio;
  SwsContext* scaler = nullptr;
  std::unique_ptr<GifEncoder> gif;
  std::unique_ptr<RecordingAudio> mixer;
  QSize size;
  int fps = 30;
  QString error;
  qint64 lastTick = -1;
  QImage lastImage;
  bool finished = false;

  ~Impl() {
    if (format && format->pb) avio_closep(&format->pb);
    avformat_free_context(format);
    av_packet_free(&packet);
    sws_freeContext(scaler);
  }

  bool fail(const QString& message, int code = 0) {
    if (error.isEmpty()) error = code < 0 ? message + " (" + ffError(code) + ")" : message;
    return false;
  }

  bool configure(Track& track) {
    track.stream = avformat_new_stream(format, nullptr);
    if (!track.stream || !track.frame)
      return fail(QObject::tr("Unable to allocate a recording track."));
    track.stream->time_base = track.codec->time_base;
    const int status = avcodec_parameters_from_context(track.stream->codecpar, track.codec);
    if (status < 0) return fail(QObject::tr("Unable to configure a recording track."), status);
    return true;
  }

  bool openVideo() {
    // Keep the OS H.264 encoder on Windows and macOS. Distribution FFmpeg
    // builds on Linux normally supply x264 or OpenH264.
    const char* choices[] = {
#ifdef Q_OS_WIN
        "h264_mf",
#elif defined(Q_OS_MACOS)
        "h264_videotoolbox",
#endif
        "libx264", "libopenh264"};
    int result = AVERROR_ENCODER_NOT_FOUND;
    for (const auto name : choices) {
      const AVCodec* encoder = avcodec_find_encoder_by_name(name);
      if (!encoder) continue;
      auto* codec = avcodec_alloc_context3(encoder);
      if (!codec) return fail(QObject::tr("Unable to allocate the H.264 encoder."));
      video.codec = codec;
      codec->width = size.width();
      codec->height = size.height();
      codec->time_base = AVRational{1, fps};
      codec->framerate = AVRational{fps, 1};
      codec->pix_fmt = QByteArray(name).startsWith("h264_") ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;
      codec->bit_rate = std::clamp<qint64>(
          static_cast<qint64>(size.width()) * size.height() * fps / 8, 1000000, 50000000);
      codec->max_b_frames = 0;
      codec->gop_size = fps * 2;
      codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
      AVDictionary* settings = nullptr;
      if (QByteArray(name) == "libx264") {
        av_dict_set(&settings, "preset", "veryfast", 0);
        av_dict_set(&settings, "tune", "zerolatency", 0);
      }
      if (QByteArray(name) == "h264_videotoolbox") av_dict_set(&settings, "realtime", "1", 0);
      result = avcodec_open2(codec, encoder, &settings);
      av_dict_free(&settings);
      if (result >= 0) break;
      avcodec_free_context(&video.codec);
    }
    if (!video.codec)
      return fail(QObject::tr("H.264 is unavailable. Check the FFmpeg encoders and frame size."),
                  result);
    if (!configure(video)) return false;
    video.stream->avg_frame_rate = video.codec->framerate;
    auto* frame = video.frame;
    frame->width = size.width();
    frame->height = size.height();
    frame->format = video.codec->pix_fmt;
#if LIBAVUTIL_VERSION_MAJOR >= 58
    frame->duration = 1;
#else
    frame->pkt_duration = 1;
#endif
    result = av_frame_get_buffer(frame, 32);
    if (result < 0) return fail(QObject::tr("Unable to allocate screen pixels."), result);
    scaler =
        sws_getContext(frame->width, frame->height, AV_PIX_FMT_BGRA, frame->width, frame->height,
                       video.codec->pix_fmt, SWS_BILINEAR, nullptr, nullptr, nullptr);
    return scaler || fail(QObject::tr("Unable to convert recording frames."));
  }

  bool openAudio(const ScreenRecordOptions& options) {
    mixer = std::make_unique<RecordingAudio>(options.systemAudio && options.microphone);
    const AVCodec* encoder = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!encoder) return fail(QObject::tr("AAC is unavailable. Try recording without audio."));
    auto* codec = avcodec_alloc_context3(encoder);
    if (!codec) return fail(QObject::tr("Unable to allocate the AAC encoder."));
    audio.codec = codec;
    codec->sample_rate = RecordingAudio::kRate;
    codec->time_base = AVRational{1, codec->sample_rate};
    codec->sample_fmt = AV_SAMPLE_FMT_FLTP;
    codec->bit_rate = 160000;
    codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    av_channel_layout_default(&codec->ch_layout, 2);
    int result = avcodec_open2(codec, encoder, nullptr);
    if (result < 0)
      return fail(QObject::tr("Unable to start AAC. Try recording without audio."), result);
    if (!configure(audio)) return false;
    audio.frame->format = codec->sample_fmt;
    audio.frame->sample_rate = codec->sample_rate;
    audio.frame->nb_samples = codec->frame_size;
    av_channel_layout_default(&audio.frame->ch_layout, 2);
    result = av_frame_get_buffer(audio.frame, 0);
    return result >= 0 || fail(QObject::tr("Unable to allocate audio samples."), result);
  }

  bool encode(Track& track, AVFrame* frame) {
    int result = avcodec_send_frame(track.codec, frame);
    if (result < 0) return fail(QObject::tr("Could not encode the recording."), result);
    while ((result = avcodec_receive_packet(track.codec, packet)) >= 0) {
      if (&track == &video && packet->duration <= 0) packet->duration = 1;
      av_packet_rescale_ts(packet, track.codec->time_base, track.stream->time_base);
      packet->stream_index = track.stream->index;
      const int written = av_interleaved_write_frame(format, packet);
      av_packet_unref(packet);
      if (written < 0) return fail(QObject::tr("Unable to write the recording."), written);
    }
    return result == AVERROR_EOF || result == AVERROR(EAGAIN) ||
           fail(QObject::tr("Unable to retrieve the encoded recording."), result);
  }

  bool writeAudio(qint64 elapsedUs, bool flush) {
    if (!mixer) return true;
    // Wait for both devices to deliver their timestamped packets.
    const qint64 limit = RecordingAudio::samples(elapsedUs - (flush ? 0 : 150000));
    while (mixer->position() < limit) {
      const int count =
          static_cast<int>(std::min<qint64>(limit - mixer->position(), audio.codec->frame_size));
      if (!flush && count < audio.codec->frame_size) break;
      auto* frame = audio.frame;
      if (av_frame_make_writable(frame) < 0) return fail(QObject::tr("Audio buffer unavailable."));
      frame->nb_samples = count;
      frame->pts = mixer->position();
      mixer->read(reinterpret_cast<float*>(frame->data[0]),
                  reinterpret_cast<float*>(frame->data[1]), count);
      if (!encode(audio, frame)) return false;
    }
    return true;
  }

  bool writeVideo(const QImage& image, qint64 tick) {
    if (image.size() != size) return fail(QObject::tr("The capture area changed while recording."));
    if (tick <= lastTick) return true;
    lastTick = tick;
    if (gif) {
      return gif->appendBgraFrame(image.constBits(), image.bytesPerLine(), tick) ||
             fail(gif->error());
    }
    AVFrame* frame = video.frame;
    if (av_frame_make_writable(frame) < 0) return fail(QObject::tr("Video buffer unavailable."));
    const uint8_t* planes[4] = {image.constBits()};
    const int strides[4] = {static_cast<int>(image.bytesPerLine())};
    if (sws_scale(scaler, planes, strides, 0, size.height(), frame->data, frame->linesize) !=
        size.height())
      return fail(QObject::tr("Unable to convert the screen frame."));
    frame->pts = tick;
    return encode(video, frame);
  }
};

RecordingWriter::RecordingWriter() : impl_(std::make_unique<Impl>()) {
}
RecordingWriter::~RecordingWriter() = default;
QString RecordingWriter::error() const {
  return impl_->error;
}

bool RecordingWriter::open(const QString& destination, const QSize& size,
                           const ScreenRecordOptions& options) {
  auto& out = *impl_;
  if (size.width() < 2 || size.height() < 2 || size.width() % 2 || size.height() % 2 ||
      !out.packet || out.format || out.gif || out.finished)
    return out.fail(QObject::tr("Invalid recording configuration."));
  out.error = out.output.prepare(destination);
  if (!out.error.isEmpty()) return false;
  out.size = size;
  out.fps = options.frameRate();
  const auto filename = out.output.workingPath().toUtf8();
  if (options.gif()) {
    out.gif = std::make_unique<GifEncoder>(out.output.workingPath(), size.width(), size.height(),
                                           out.fps);
    return out.gif->isReady() || out.fail(out.gif->error());
  }
  int result = avformat_alloc_output_context2(&out.format, nullptr, "mp4", filename.constData());
  if (result < 0 || !out.format)
    return out.fail(QObject::tr("Unable to create the MP4 file."), result);
  if (!out.openVideo() || (options.hasAudio() && !out.openAudio(options))) return false;
  result = avio_open(&out.format->pb, filename.constData(), AVIO_FLAG_WRITE);
  if (result < 0) return out.fail(QObject::tr("Unable to open the recording file."), result);
  result = avformat_write_header(out.format, nullptr);
  return result >= 0 || out.fail(QObject::tr("Unable to write the MP4 header."), result);
}

void RecordingWriter::addAudio(const AudioBlock& block, qint64 startUs, qint64 minimumUs) {
  if (impl_->mixer) impl_->mixer->append(block, startUs, minimumUs);
}

bool RecordingWriter::append(const QImage& image, qint64 timeUs) {
  auto& out = *impl_;
  if (out.finished || !out.error.isEmpty()) return false;
  if (image.format() != QImage::Format_ARGB32 && image.format() != QImage::Format_RGB32)
    return out.fail(QObject::tr("Unsupported screen pixel format."));
  out.lastImage = image;
  return out.writeVideo(image, timeUs * out.fps / 1000000) && out.writeAudio(timeUs, false);
}

bool RecordingWriter::finish(qint64 timeUs) {
  auto& out = *impl_;
  if (out.finished || !out.error.isEmpty()) return false;
  out.finished = true;
  if (out.lastTick < 0) return out.fail(QObject::tr("No video frames were captured."));
  const qint64 ticks = std::max(out.lastTick + 1, (timeUs * out.fps + 500000) / 1000000);
  if (!out.writeVideo(out.lastImage, ticks - 1)) return false;
  if (out.gif) {
    if (!out.gif->finish()) return out.fail(out.gif->error());
    out.gif.reset();
  } else {
    if (!out.writeAudio(ticks * 1000000 / out.fps, true)) return false;
    if (!out.encode(out.video, nullptr) || (out.mixer && !out.encode(out.audio, nullptr)))
      return false;
    const int trailer = av_write_trailer(out.format);
    const int closed = avio_closep(&out.format->pb);
    if (trailer < 0 || closed < 0)
      return out.fail(QObject::tr("Unable to finish writing the MP4 file."),
                      trailer < 0 ? trailer : closed);
  }
  out.error = out.output.publish(out.mixer != nullptr);
  return out.error.isEmpty();
}
