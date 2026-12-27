#include "SpeechAudio.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/common.h>
#include <libavutil/dict.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>

namespace SpeechAudio {
namespace {

bool localFile(const QString& path) {
  if (path.isEmpty() || path.contains(QChar::Null) || path.contains("://") ||
      QDir::fromNativeSeparators(path).startsWith("//"))
    return false;
#ifdef Q_OS_WIN
  const QString root = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath().left(3));
  if (!root.endsWith(":\\") || GetDriveTypeW(root.toStdWString().c_str()) == DRIVE_REMOTE)
    return false;
#endif
  return QFileInfo(path).isFile();
}

struct Input {
  const std::atomic_bool& cancel;
  AVIOContext* file = nullptr;
  AVFormatContext* format = nullptr;

  ~Input() {
    avformat_close_input(&format);
    avio_closep(&file);
  }

  int open(const QString& path) {
    format = avformat_alloc_context();
    if (!format) return AVERROR(ENOMEM);
    format->interrupt_callback.callback = [](void* opaque) -> int {
      return static_cast<Input*>(opaque)->cancel.load();
    };
    format->interrupt_callback.opaque = this;

    // Open exactly one local file. Refuse playlists and any additional I/O
    // requested by a container (including external MOV data references).
    const QByteArray name = ("file:" + QFileInfo(path).absoluteFilePath()).toUtf8();
    int rc = avio_open2(&file, name.constData(), AVIO_FLAG_READ,
                        &format->interrupt_callback, nullptr);
    if (rc < 0) return rc;
    constexpr auto formats = "mov,matroska,avi,flv,mpegts,mpeg,asf,mxf,wav,w64,aiff,amr,mp3,aac,"
                             "ac3,eac3,flac,ape,ogg,caf,wv,au,tta,dts,mpc,mpc8,dsf,rm";
    if ((rc = av_opt_set(format, "format_whitelist", formats, 0)) < 0 ||
        (rc = av_opt_set(format, "protocol_whitelist", "none", 0)) < 0)
      return rc;
    format->pb = file;
    format->io_open = [](AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**) {
      return AVERROR(EACCES);
    };
    rc = avformat_open_input(&format, name.constData(), nullptr, nullptr);
    if (rc < 0) return rc;
    return avformat_find_stream_info(format, nullptr);
  }
};

struct Reader : Input {
  const Consumer& consume;
  AVCodecContext* codec = nullptr;
  AVPacket* packet = nullptr;
  AVFrame* frame = nullptr;
  AVFrame* output = nullptr;
  SwrContext* resampler = nullptr;
  qint64 durationMs = 0;
  qint64 origin = 0;
  qint64 nextSample = 0;
  bool producedAudio = false;

  Reader(const std::atomic_bool& flag, const Consumer& callback)
      : Input{flag}, consume(callback) {}

  ~Reader() {
    swr_free(&resampler);
    av_frame_free(&output);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&codec);
  }

  int openAudio(const QString& path, int streamIndex) {
    if (streamIndex < -1) return AVERROR_STREAM_NOT_FOUND;
    int rc = open(path);
    if (rc < 0) return rc;
    if (cancel) return AVERROR_EXIT;
    const AVCodec* decoder = nullptr;
    const int index = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, streamIndex, -1, &decoder, 0);
    if (index < 0) return index;
    for (unsigned i = 0; i < format->nb_streams; ++i)
      if (int(i) != index) format->streams[i]->discard = AVDISCARD_ALL;

    AVStream* stream = format->streams[index];
    if (format->duration > 0) durationMs = format->duration / (AV_TIME_BASE / 1000);
    if (format->start_time != AV_NOPTS_VALUE)
      origin = av_rescale_q(format->start_time, AVRational{1, AV_TIME_BASE}, stream->time_base);
    else if (stream->start_time != AV_NOPTS_VALUE)
      origin = stream->start_time;
    codec = avcodec_alloc_context3(decoder);
    packet = av_packet_alloc();
    frame = av_frame_alloc();
    output = av_frame_alloc();
    resampler = swr_alloc();
    if (!codec || !packet || !frame || !output || !resampler) return AVERROR(ENOMEM);
    rc = avcodec_parameters_to_context(codec, stream->codecpar);
    if (rc < 0) return rc;
    codec->pkt_timebase = stream->time_base;
    rc = avcodec_open2(codec, decoder, nullptr);
    return rc < 0 ? rc : index;
  }

  int convert(AVFrame* input) {
    // Reuse the output allocation for steady-state decoding. Let FFmpeg
    // size a new frame on startup, a format change or a larger packet.
    if (!swr_is_initialized(resampler) ||
        (input && swr_get_out_samples(resampler, input->nb_samples) >
                      output->linesize[0] / int(sizeof(float)))) {
      av_frame_unref(output);
      av_channel_layout_default(&output->ch_layout, 1);
      output->sample_rate = kSampleRate;
      output->format = AV_SAMPLE_FMT_FLT;
    }
    output->nb_samples = 0;
    const int rc = swr_convert_frame(resampler, output, input);
    if (rc < 0) return rc;
    const int count = output->nb_samples;
    if (count == 0) return 0;
    const float* samples = reinterpret_cast<const float*>(output->data[0]);
    if (cancel || !consume(samples, count, nextSample / (kSampleRate / 1000), durationMs))
      return AVERROR_EXIT;
    nextSample = av_sat_add64(nextSample, count);
    producedAudio = true;
    return count;
  }

  int drain() {
    if (!swr_is_initialized(resampler)) return 0;
    int rc;
    do {
      rc = convert(nullptr);
    } while (rc > 0);
    swr_close(resampler);
    return rc;
  }

  int processFrame() {
    if (frame->sample_rate <= 0 || frame->ch_layout.nb_channels <= 0)
      return AVERROR_INVALIDDATA;
    if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
      av_channel_layout_default(&frame->ch_layout, frame->ch_layout.nb_channels);

    // Use integer sample counts for contiguous audio, avoiding accumulated
    // millisecond rounding. Keep genuine timeline gaps without filling them
    // with silence or allowing the resampler to mix across the gap.
    if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
      const qint64 pts = av_rescale_q(av_sat_sub64(frame->best_effort_timestamp, origin),
                                      codec->pkt_timebase, AVRational{1, kSampleRate});
      const bool active = swr_is_initialized(resampler);
      const qint64 delay = active ? swr_get_delay(resampler, kSampleRate) : 0;
      if (!active || pts > av_sat_add64(nextSample, delay + kSampleRate / 50)) {
        const int rc = drain();
        if (rc < 0) return rc;
        nextSample = std::max(nextSample, pts);
      }
    }
    int rc = convert(frame);
    if (rc == AVERROR_INPUT_CHANGED) {
      rc = drain();
      if (rc >= 0) rc = convert(frame);
    }
    return rc;
  }

  int run(const QString& path, int streamIndex) {
    const int index = openAudio(path, streamIndex);
    if (index < 0) return index;
    while (!cancel) {
      int rc = av_read_frame(format, packet);
      const bool eof = rc == AVERROR_EOF;
      if (!eof && rc < 0) return rc;
      if (!eof && packet->stream_index != index) {
        av_packet_unref(packet);
        continue;
      }
      rc = avcodec_send_packet(codec, eof ? nullptr : packet);
      av_packet_unref(packet);
      if (rc < 0) return rc;
      while (!cancel && (rc = avcodec_receive_frame(codec, frame)) >= 0) {
        rc = processFrame();
        av_frame_unref(frame);
        if (rc < 0) return rc;
      }
      if (rc < 0 && rc != AVERROR(EAGAIN) && rc != AVERROR_EOF) return rc;
      if (eof) {
        if (file->error < 0) return file->error;
        rc = drain();
        return rc < 0 || producedAudio ? rc : AVERROR_INVALIDDATA;
      }
    }
    return AVERROR_EXIT;
  }
};

}  // namespace

QVector<Track> tracks(const QString& path, const std::atomic_bool& cancel) {
  if (cancel || !localFile(path)) return {};
  Input input{cancel};
  if (input.open(path) < 0) return {};
  QVector<Track> result;
  for (unsigned i = 0; i < input.format->nb_streams; ++i) {
    if (cancel) return {};
    const auto* stream = input.format->streams[i];
    const auto* params = stream->codecpar;
    if (params->codec_type != AVMEDIA_TYPE_AUDIO || params->ch_layout.nb_channels <= 0 ||
        params->sample_rate <= 0 || !avcodec_find_decoder(params->codec_id))
      continue;
    const auto tag = [stream](const char* key) {
      const auto* entry = av_dict_get(stream->metadata, key, nullptr, 0);
      return entry ? QString::fromUtf8(entry->value).simplified() : QString();
    };
    QString title = tag("title");
    if (title.isEmpty()) {
      title = tag("handler_name");
      if (title == "SoundHandler") title.clear();
    }
    QString language = tag("language");
    if (language == "und") language.clear();
    result.append(Track{stream->index, title, language, params->ch_layout.nb_channels});
  }
  return result;
}

QString decode(const QString& path, const std::atomic_bool& cancel, const Consumer& consume,
               int streamIndex) {
  if (cancel) return {};
  if (!localFile(path))
    return QCoreApplication::translate("SpeechAudio", "Choose a local audio or video file.");
  Reader reader{cancel, consume};
  const int rc = reader.run(path, streamIndex);
  if (cancel || rc >= 0 || rc == AVERROR_EXIT) return {};
  if (rc == AVERROR_STREAM_NOT_FOUND && streamIndex != -1)
    return QCoreApplication::translate("SpeechAudio", "The selected audio track is unavailable.");
  if (rc == AVERROR_STREAM_NOT_FOUND)
    return QCoreApplication::translate("SpeechAudio", "This file has no audio track.");
  char message[AV_ERROR_MAX_STRING_SIZE] = {};
  av_strerror(rc, message, sizeof(message));
  return QCoreApplication::translate("SpeechAudio", "Could not read the audio (%1).")
      .arg(QString::fromUtf8(message));
}

}  // namespace SpeechAudio
