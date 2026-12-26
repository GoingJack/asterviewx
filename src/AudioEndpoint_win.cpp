#include "AudioEndpoint_win.h"

#include <QObject>
#include <cstring>

QString AudioEndpoint::error(HRESULT code) const {
  const QString name =
      input_ == AudioBlock::System ? QObject::tr("System audio") : QObject::tr("Microphone");
  return QObject::tr(
             "%1 is unavailable (0x%2). Check device permissions or deselect this input and retry.")
      .arg(name)
      .arg(static_cast<quint32>(code), 8, 16, QChar('0'));
}

QString AudioEndpoint::open(AudioBlock::Input input) {
  input_ = input;
  receivedFrames_ = 0;
  const bool system = input == AudioBlock::System;
  winrt::com_ptr<IMMDeviceEnumerator> enumerator;
  HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), enumerator.put_void());
  if (FAILED(hr)) return error(hr);
  winrt::com_ptr<IMMDevice> endpoint;
  hr = enumerator->GetDefaultAudioEndpoint(system ? eRender : eCapture, eConsole, endpoint.put());
  if (FAILED(hr)) return error(hr);
  hr = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client_.put_void());
  if (FAILED(hr)) return error(hr);
  WAVEFORMATEX* format = nullptr;
  hr = client_->GetMixFormat(&format);
  if (FAILED(hr) || !format) return error(hr);
  const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> owned(format, CoTaskMemFree);
  auto tag = static_cast<DWORD>(format->wFormatTag);
  if (tag == WAVE_FORMAT_EXTENSIBLE && format->cbSize >= 22)
    tag = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(format)->SubFormat.Data1;
  floating_ = tag == WAVE_FORMAT_IEEE_FLOAT;
  rate_ = format->nSamplesPerSec;
  bytes_ = format->wBitsPerSample / 8;
  channels_ = format->nChannels;
  align_ = format->nBlockAlign;
  if ((!floating_ && tag != WAVE_FORMAT_PCM) || (floating_ && bytes_ != 4) || bytes_ < 2 ||
      bytes_ > 4 || channels_ < 1 || align_ < channels_ * bytes_ || rate_ <= 0)
    return error(AUDCLNT_E_UNSUPPORTED_FORMAT);
  hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, system ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0,
                           2000000, 0, format, nullptr);
  if (FAILED(hr)) return error(hr);
  hr = client_->GetService(__uuidof(IAudioCaptureClient), capture_.put_void());
  if (FAILED(hr)) return error(hr);
  LARGE_INTEGER ticks{}, frequency{};
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&ticks);
  offset_ = captureTimeUs() -
            static_cast<qint64>(static_cast<double>(ticks.QuadPart) * 1000000 / frequency.QuadPart);
  hr = client_->Start();
  return FAILED(hr) ? error(hr) : QString();
}

float AudioEndpoint::sample(const BYTE* data) const {
  if (floating_) {
    float value;
    std::memcpy(&value, data, sizeof(value));
    return value;
  }
  // Little-endian signed PCM. Align 16/24 bit data to the sign bit of int32.
  qint32 value = 0;
  std::memcpy(reinterpret_cast<BYTE*>(&value) + 4 - bytes_, data, bytes_);
  return value / 2147483648.0f;
}

QString AudioEndpoint::poll(std::vector<AudioBlock>& blocks) {
  if (!capture_) return {};
  for (int i = 0; i < 64; ++i) {
    UINT32 count = 0;
    HRESULT hr = capture_->GetNextPacketSize(&count);
    if (FAILED(hr)) return error(hr);
    if (!count) break;
    BYTE* data = nullptr;
    DWORD flags = 0;
    UINT64 timestamp = 0;
    hr = capture_->GetBuffer(&data, &count, &flags, nullptr, &timestamp);
    if (hr == AUDCLNT_S_BUFFER_EMPTY) break;
    if (FAILED(hr)) return error(hr);
    if (count && data && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
      AudioBlock block;
      block.input = input_;
      block.sampleRate = rate_;
      block.startUs = timestamp && !(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)
                          ? offset_ + static_cast<qint64>(timestamp / 10)
                          : captureTimeUs() - qint64(count) * 1000000 / rate_;
      block.stereo.resize(count * 2);
      for (UINT32 frame = 0; frame < count; ++frame) {
        const BYTE* p = data + frame * align_;
        block.stereo[2 * frame] = sample(p);
        block.stereo[2 * frame + 1] = sample(channels_ > 1 ? p + bytes_ : p);
      }
      blocks.push_back(std::move(block));
    }
    receivedFrames_ += count;
    hr = capture_->ReleaseBuffer(count);
    if (FAILED(hr)) return error(hr);
  }
  return {};
}

void AudioEndpoint::close() {
  if (client_) client_->Stop();
  capture_ = nullptr;
  client_ = nullptr;
}
