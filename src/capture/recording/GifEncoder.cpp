#include "GifEncoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include <QObject>

namespace {
QString ffmpegError(int result) {
  char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
  av_strerror(result, buffer, sizeof(buffer));
  return QString::fromUtf8(buffer);
}
}  // namespace

struct GifEncoder::Impl {
  QString path;
  QString failure;
  AVFormatContext* format = nullptr;
  AVCodecContext* codec = nullptr;
  AVStream* stream = nullptr;
  AVFrame* frame = nullptr;
  SwsContext* scaler = nullptr;
  qint64 frameIndex = 0;
  bool headerWritten = false;
  bool finished = false;

  void setError(const QString& message) {
    if (failure.isEmpty()) failure = message;
  }

  void release() {
    if (scaler) sws_freeContext(scaler);
    if (frame) av_frame_free(&frame);
    if (codec) avcodec_free_context(&codec);
    if (format) {
      if (format->pb) avio_closep(&format->pb);
      avformat_free_context(format);
    }
    scaler = nullptr;
    frame = nullptr;
    codec = nullptr;
    format = nullptr;
    stream = nullptr;
  }
};

GifEncoder::GifEncoder(const QString& outputPath, int width, int height, int fps)
    : impl_(std::make_unique<Impl>()) {
  impl_->path = outputPath;
  if (width < 2 || height < 2 || fps < 1) {
    impl_->setError(QObject::tr("Invalid GIF frame size or frame rate."));
    return;
  }
  const int allocateResult = avformat_alloc_output_context2(&impl_->format, nullptr, "gif",
                                                            outputPath.toUtf8().constData());
  if (allocateResult < 0 || !impl_->format) {
    impl_->setError(
        QObject::tr("Unable to create the GIF file: %1").arg(ffmpegError(allocateResult)));
    return;
  }
  const AVCodec* encoder = avcodec_find_encoder(AV_CODEC_ID_GIF);
  if (!encoder) {
    impl_->setError(QObject::tr("This FFmpeg build does not include the GIF encoder."));
    return;
  }
  impl_->stream = avformat_new_stream(impl_->format, nullptr);
  impl_->codec = avcodec_alloc_context3(encoder);
  if (!impl_->stream || !impl_->codec) {
    impl_->setError(QObject::tr("Unable to initialize the GIF encoder."));
    return;
  }
  impl_->codec->codec_id = AV_CODEC_ID_GIF;
  impl_->codec->codec_type = AVMEDIA_TYPE_VIDEO;
  impl_->codec->width = width;
  impl_->codec->height = height;
  impl_->codec->pix_fmt = AV_PIX_FMT_RGB8;
  impl_->codec->time_base = AVRational{1, fps};
  impl_->codec->framerate = AVRational{fps, 1};
  if (impl_->format->oformat->flags & AVFMT_GLOBALHEADER)
    impl_->codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  int result = avcodec_open2(impl_->codec, encoder, nullptr);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to start the GIF encoder: %1").arg(ffmpegError(result)));
    return;
  }
  result = avcodec_parameters_from_context(impl_->stream->codecpar, impl_->codec);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to configure the GIF stream: %1").arg(ffmpegError(result)));
    return;
  }
  impl_->stream->time_base = impl_->codec->time_base;
  impl_->frame = av_frame_alloc();
  if (!impl_->frame) {
    impl_->setError(QObject::tr("Unable to allocate a GIF frame."));
    return;
  }
  impl_->frame->format = impl_->codec->pix_fmt;
  impl_->frame->width = width;
  impl_->frame->height = height;
  result = av_frame_get_buffer(impl_->frame, 32);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to allocate GIF pixels: %1").arg(ffmpegError(result)));
    return;
  }
  impl_->scaler = sws_getContext(width, height, AV_PIX_FMT_BGRA, width, height, AV_PIX_FMT_RGB8,
                                 SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (!impl_->scaler) {
    impl_->setError(QObject::tr("Unable to convert screen frames for GIF encoding."));
    return;
  }
  result = avio_open(&impl_->format->pb, outputPath.toUtf8().constData(), AVIO_FLAG_WRITE);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to open the GIF file: %1").arg(ffmpegError(result)));
    return;
  }
  // The GIF muxer normally infers durations from the next packet. Its
  // fallback for the last frame can be just one centisecond, even at 10 fps.
  const int finalDelay = qMax(1, qRound(100.0 / fps));
  result = av_opt_set_int(impl_->format->priv_data, "final_delay", finalDelay, 0);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to configure GIF timing: %1").arg(ffmpegError(result)));
    return;
  }
  result = avformat_write_header(impl_->format, nullptr);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to write the GIF header: %1").arg(ffmpegError(result)));
    return;
  }
  impl_->headerWritten = true;
}

GifEncoder::~GifEncoder() {
  if (impl_ && !impl_->finished) finish();
  if (impl_) impl_->release();
}

bool GifEncoder::isReady() const {
  return impl_ && impl_->failure.isEmpty() && impl_->headerWritten;
}
QString GifEncoder::error() const {
  return impl_ ? impl_->failure : QString();
}

bool GifEncoder::appendBgraFrame(const unsigned char* data, int bytesPerLine, qint64 tick) {
  if (!isReady() || !data || impl_->finished) return false;
  int result = av_frame_make_writable(impl_->frame);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to update a GIF frame: %1").arg(ffmpegError(result)));
    return false;
  }
  const uint8_t* input[4] = {data};
  const int stride[4] = {bytesPerLine};
  if (sws_scale(impl_->scaler, input, stride, 0, impl_->codec->height, impl_->frame->data,
                impl_->frame->linesize) != impl_->codec->height) {
    impl_->setError(QObject::tr("Unable to convert a GIF frame."));
    return false;
  }
  impl_->frame->pts = tick < 0 ? impl_->frameIndex : tick;
  impl_->frameIndex = impl_->frame->pts + 1;
  result = avcodec_send_frame(impl_->codec, impl_->frame);
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to encode a GIF frame: %1").arg(ffmpegError(result)));
    return false;
  }
  AVPacket* packet = av_packet_alloc();
  if (!packet) {
    impl_->setError(QObject::tr("Unable to allocate a GIF packet."));
    return false;
  }
  while ((result = avcodec_receive_packet(impl_->codec, packet)) >= 0) {
    if (packet->duration <= 0) packet->duration = 1;
    av_packet_rescale_ts(packet, impl_->codec->time_base, impl_->stream->time_base);
    packet->stream_index = impl_->stream->index;
    result = av_interleaved_write_frame(impl_->format, packet);
    av_packet_unref(packet);
    if (result < 0) break;
  }
  av_packet_free(&packet);
  if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) result = 0;
  if (result < 0) {
    impl_->setError(QObject::tr("Unable to write the GIF frame: %1").arg(ffmpegError(result)));
    return false;
  }
  return true;
}

bool GifEncoder::finish() {
  if (!impl_ || impl_->finished) return impl_ && impl_->failure.isEmpty();
  impl_->finished = true;
  if (!impl_->headerWritten || !impl_->failure.isEmpty()) return false;
  if (impl_->frameIndex == 0) {
    impl_->setError(QObject::tr("No screen frames were captured."));
    return false;
  }
  int result = avcodec_send_frame(impl_->codec, nullptr);
  AVPacket* packet = av_packet_alloc();
  if (!packet) {
    impl_->setError(QObject::tr("Unable to finalize the GIF file."));
    return false;
  }
  while (result >= 0 && (result = avcodec_receive_packet(impl_->codec, packet)) >= 0) {
    if (packet->duration <= 0) packet->duration = 1;
    av_packet_rescale_ts(packet, impl_->codec->time_base, impl_->stream->time_base);
    packet->stream_index = impl_->stream->index;
    result = av_interleaved_write_frame(impl_->format, packet);
    av_packet_unref(packet);
  }
  av_packet_free(&packet);
  if (result == AVERROR_EOF || result == AVERROR(EAGAIN)) result = 0;
  if (result >= 0) result = av_write_trailer(impl_->format);
  if (impl_->format->pb) {
    const int closeResult = avio_closep(&impl_->format->pb);
    if (result >= 0) result = closeResult;
  }
  if (result < 0)
    impl_->setError(QObject::tr("Unable to finalize the GIF file: %1").arg(ffmpegError(result)));
  return impl_->failure.isEmpty();
}
