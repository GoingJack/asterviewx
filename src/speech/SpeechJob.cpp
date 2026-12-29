#include "SpeechJob.h"

#include "SpeechAudio.h"
#include "SpeechFocus.h"
#include "SpeechModels.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <whisper.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <mutex>
#include <vector>

#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

namespace {
constexpr int rate = SpeechAudio::kSampleRate;
constexpr int window = 30 * rate;
constexpr int perMs = rate / 1000;
constexpr int perCs = rate / 100;

QString baseDirectory(const QString& directory) {
  if (QFileInfo::exists(QDir(directory).filePath(Speech::base.file))) return directory;
  const auto data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  return data.isEmpty() ? directory : QDir(data).filePath("speech");
}

bool cpuSupported() {
  // ggml-cpu is compiled separately. Avoid entering its AVX2 kernels on a
  // legacy x64 machine while retaining ordinary playback on those systems.
#if defined(_MSC_VER) && defined(_M_X64)
  int regs[4];
  __cpuid(regs, 1);
  constexpr int required = (1 << 12) | (1 << 27) | (1 << 28) | (1 << 29);
  if ((regs[2] & required) != required || (_xgetbv(0) & 6) != 6) return false;
  __cpuidex(regs, 7, 0);
  return (regs[1] & (1 << 5)) != 0;
#elif defined(__x86_64__) && defined(__GNUC__)
  return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") &&
         __builtin_cpu_supports("f16c");
#else
  return true;
#endif
}

// Pass the exact verified bytes to the engine. This also handles Unicode
// paths on Windows and prevents a broken model from reaching ggml.
template <typename Init, typename Params>
auto load(const QString& directory, Speech::Model model, Init init, Params params)
    -> decltype(init(nullptr, params)) {
  QFile file(QDir(directory).filePath(model.file));
  if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024 * 1024) return nullptr;
  QByteArray bytes = file.readAll();
  if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != model.sha256)
    return nullptr;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::ReadOnly);
  whisper_model_loader loader{
      &buffer,
      [](void* ptr, void* output, size_t size) {
        return size_t(std::max<qint64>(0, static_cast<QBuffer*>(ptr)->read(
                                             static_cast<char*>(output), qint64(size))));
      },
      [](void* ptr) { return static_cast<QBuffer*>(ptr)->atEnd(); },
      [](void*) {}};
  return init(&loader, params);
}

// Split near a pause, leaving the tail for the next window. For speech
// without a VAD boundary use the quietest 80 ms in the last few seconds.
int splitPoint(const float* samples, whisper_vad_segments* voices) {
  for (int i = whisper_vad_segments_n_segments(voices) - 1; i > 0; --i) {
    const int start = int(whisper_vad_segments_get_segment_t0(voices, i) * perCs);
    const int end = int(whisper_vad_segments_get_segment_t1(voices, i - 1) * perCs);
    if (start >= 20 * rate && start <= 29 * rate) return (end + start) / 2;
  }
  double best = std::numeric_limits<double>::max();
  int cut = 28 * rate;
  constexpr int block = 80 * perMs;
  for (int offset = 24 * rate; offset + block <= 29 * rate; offset += block) {
    double energy = 0;
    for (int i = offset; i < offset + block; ++i) energy += samples[i] * samples[i];
    if (energy < best) {
      best = energy;
      cut = offset + block / 2;
    }
  }
  return cut;
}
}  // namespace

QString SpeechJob::modelDirectory() {
  const QDir app(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
  return app.absoluteFilePath("../Resources/speech");
#elif defined(Q_OS_LINUX)
  if (!app.exists("speech")) return app.absoluteFilePath("../share/asterviewx/speech");
#endif
  return app.absoluteFilePath("speech");
}

bool SpeechJob::hasBaseModel() {
  return QFileInfo::exists(QDir(baseDirectory(modelDirectory())).filePath(Speech::base.file));
}

SpeechJob::SpeechJob(QString path, QByteArray language, bool useBase, QObject* parent,
                     QString directory, bool focus, int streamIndex)
    : QThread(parent), path_(std::move(path)), language_(std::move(language)),
      useBase_(useBase), directory_(std::move(directory)), focus_(focus), streamIndex_(streamIndex) {}

SpeechJob::~SpeechJob() {
  cancel();
  wait();
}

void SpeechJob::run() {
  QString error;
  try {
    if (!cancelled_) error = transcribe();
  } catch (const std::exception&) {
    error = tr("Could not run the local speech model.");
  }
  emit completed(error, cancelled_.load());
}

QString SpeechJob::transcribe() {
  if (!cpuSupported()) return tr("Transcription requires an AVX2-capable CPU on x64.");
  static std::once_flag logging;
  std::call_once(logging, [] {
    whisper_log_set([](ggml_log_level, const char*, void*) {}, nullptr);
  });
  auto vp = whisper_vad_default_context_params();
  vp.use_gpu = false;
  vp.n_threads = 1;
  std::unique_ptr<whisper_vad_context, decltype(&whisper_vad_free)> detector(
      load(directory_, Speech::vad, whisper_vad_init_with_params, vp), whisper_vad_free);
  const auto model = useBase_ ? Speech::base : Speech::tiny;
  const QString modelDir = useBase_ ? baseDirectory(directory_) : directory_;
  auto cp = whisper_context_default_params();
  cp.use_gpu = false;
  std::unique_ptr<whisper_context, decltype(&whisper_free)> context(
      detector && !cancelled_ ? load(modelDir, model, whisper_init_with_params, cp) : nullptr,
      whisper_free);
  if (!context)
    return tr("Missing or damaged model. Restore %1 in the speech folder.")
        .arg(detector ? model.file : Speech::vad.file);

  auto vad = whisper_vad_default_params();
  vad.min_silence_duration_ms = 320;
  vad.speech_pad_ms = 140;
  auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
  if (focus_) {
    params.suppress_nst = true;
    params.no_speech_thold = 0.45f;
    params.logprob_thold = -0.7f;
  }
  params.n_threads = std::clamp(QThread::idealThreadCount() / 2, 1, 6);
  params.print_realtime = params.print_progress = params.print_timestamps = false;
  params.greedy.best_of = 1;
  params.temperature_inc = 0;
  params.no_context = true;
  params.language = language_.constData();
  if (language_ == "zh") params.initial_prompt = u8"以下是普通话的简体中文转写。";
  params.abort_callback_user_data = &cancelled_;
  params.abort_callback = [](void* flag) { return static_cast<std::atomic_bool*>(flag)->load(); };

  std::vector<float> pending;
  pending.reserve(window);
  std::vector<float> enhanced;
  bool detectedSpeech = false;
  qint64 origin = 0;
  qint64 lastEnd = 0;
  auto recognize = [&](auto& self, const float* samples, int first, int end, bool retry) -> bool {
    auto* ctx = context.get();
    if (cancelled_) return false;
    if (whisper_full(ctx, params, samples + first, end - first) != 0) return false;
    if (focus_ && retry && end - first >= 4 * rate) {
      // Retry only a failed window, before emitting any of its subtitles.
      // Splitting bounds the cost and clears the repetitive decoder state.
      for (int i = 0; i < whisper_full_n_segments(ctx); ++i) {
        if (!SpeechFocus::hasLoop(QString::fromUtf8(whisper_full_get_segment_text(ctx, i)))) continue;
        const int middle = ((first + end) / (2 * perMs)) * perMs;
        return self(self, samples, first, middle, false) &&
               self(self, samples, middle, end, false);
      }
    }
    const qint64 offset = origin + first / perMs;
    const qint64 limit = origin + end / perMs;
    for (int i = 0; i < whisper_full_n_segments(ctx) && !cancelled_; ++i) {
      const QString text = QString::fromUtf8(whisper_full_get_segment_text(ctx, i)).simplified();
      const qint64 start = std::max<qint64>(lastEnd, offset + 10 * whisper_full_get_segment_t0(ctx, i));
      const qint64 stop = std::min<qint64>(limit, offset + 10 * whisper_full_get_segment_t1(ctx, i));
      if (text.isEmpty() || start >= stop) continue;
      if (focus_ && SpeechFocus::hasLoop(text)) continue;
      emit segment(start, stop, text);
      lastEnd = stop;
    }
    return !cancelled_;
  };
  auto flush = [&](bool final) {
    const int count = int(pending.size());
    if (count == 0) return true;
    if (focus_ && !SpeechFocus::enhance(pending, enhanced, cancelled_)) return false;
    const float* samples = focus_ ? enhanced.data() : pending.data();
    std::unique_ptr<whisper_vad_segments, decltype(&whisper_vad_free_segments)> voices(
        whisper_vad_segments_from_samples(detector.get(), vad, samples, count),
        whisper_vad_free_segments);
    if (!voices) return false;
    const int n = whisper_vad_segments_n_segments(voices.get());
    if (n) detectedSpeech = true;
    // Keep a second of lookahead even if VAD missed a syllable at the edge.
    int cut = final ? count : count - rate;
    if (n > 0 && !cancelled_) {
      // Silero and Whisper use centiseconds. Keep interior pauses on the
      // original clock so exported subtitles stay in sync with the video.
      const auto startAt = [&](int i) {
        return int(whisper_vad_segments_get_segment_t0(voices.get(), i) * perCs);
      };
      const auto endAt = [&](int i) {
        return int(whisper_vad_segments_get_segment_t1(voices.get(), i) * perCs);
      };
      if (!final && endAt(n - 1) > cut) cut = splitPoint(samples, voices.get());
      // A long pause may mark a change of speaker or language. Re-detect it
      // separately instead of letting the first language mask the rest.
      const int gap = (focus_ ? 900 : 1500) * perMs;
      for (int i = 0; i < n && startAt(i) < cut; ++i) {
        const int first = startAt(i);
        while (i + 1 < n && startAt(i + 1) < cut && startAt(i + 1) - endAt(i) < gap)
          ++i;
        const int end = std::min(endAt(i), cut);
        if (end > first && !recognize(recognize, samples, first, end, true)) return false;
      }
    }
    origin += cut / perMs;
    pending.erase(pending.begin(), pending.begin() + cut);
    return !cancelled_;
  };

  qint64 reported = -1000;
  bool ok = true;
  const auto consume = [&](const float* data, int count, qint64 time, qint64 duration) {
    if (time > origin + qint64(pending.size()) / perMs + 10 && !(ok = flush(true))) return false;
    if (pending.empty()) origin = time;
    if (time >= reported + 1000) {
      emit progress(time, duration);
      reported = time;
    }
    while (count > 0 && !cancelled_) {
      const int take = std::min(count, window - int(pending.size()));
      pending.insert(pending.end(), data, data + take);
      data += take;
      count -= take;
      if (pending.size() == window && !(ok = flush(false))) return false;
    }
    return !cancelled_;
  };
  const auto error = SpeechAudio::decode(path_, cancelled_, consume, streamIndex_);
  if (cancelled_ || !error.isEmpty()) return error;
  if (!ok || !flush(true)) return tr("Could not run the local speech model.");
  if (lastEnd > 0) return {};
  if (focus_ && detectedSpeech)
    return tr("Could not transcribe the voices clearly. Try a different audio track or turn off Enhance speech.");
  return tr("No speech detected.");
}
