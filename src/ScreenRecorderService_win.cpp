#include "ScreenRecorderService.h"
#include "GifEncoder.h"

#include <Windows.Graphics.Capture.Interop.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3d11.h>
#include <winrt/base.h>

#include <QGuiApplication>
#include <QMetaObject>
#include <QScreen>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace {

struct __declspec(uuid("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1"))
    IDirect3DDxgiInterfaceAccess : IUnknown {
  virtual HRESULT __stdcall GetInterface(REFIID iid, void** object) = 0;
};

template <typename T>
winrt::com_ptr<T> dxgiInterface(const winrt::Windows::Foundation::IInspectable& object) {
  auto access = object.as<IDirect3DDxgiInterfaceAccess>();
  winrt::com_ptr<T> result;
  winrt::check_hresult(access->GetInterface(winrt::guid_of<T>(), result.put_void()));
  return result;
}

extern "C" HRESULT __stdcall CreateDirect3D11DeviceFromDXGIDevice(
    IDXGIDevice* dxgiDevice, IInspectable** graphicsDevice);

QString hresultMessage(const QString& prefix, HRESULT result) {
  return QString("%1 (0x%2)").arg(prefix).arg(static_cast<quint32>(result), 8, 16,
                                                QLatin1Char('0'));
}

HMONITOR monitorForScreen(QScreen* screen) {
  if (screen) {
    struct MonitorLookup {
      QString deviceName;
      HMONITOR result = nullptr;
    } lookup{screen->name(), nullptr};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
          auto* lookup = reinterpret_cast<MonitorLookup*>(data);
          MONITORINFOEX info{};
          info.cbSize = sizeof(info);
          if (GetMonitorInfo(monitor, &info) &&
              QString::fromLocal8Bit(info.szDevice).compare(
                  lookup->deviceName, Qt::CaseInsensitive) == 0) {
            lookup->result = monitor;
            return FALSE;
          }
          return TRUE;
        },
        reinterpret_cast<LPARAM>(&lookup));
    if (lookup.result) return lookup.result;
  }
  const QRect geometry = screen ? screen->geometry()
                                : QGuiApplication::primaryScreen()->geometry();
  const POINT center{geometry.x() + geometry.width() / 2,
                     geometry.y() + geometry.height() / 2};
  return MonitorFromPoint(center, MONITOR_DEFAULTTONULL);
}

void setFrameSize(IMFMediaType* type, UINT32 width, UINT32 height) {
  MFSetAttributeSize(type, MF_MT_FRAME_SIZE, width, height);
  MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
}

}  // namespace

class ScreenRecorderImpl {
 public:
  explicit ScreenRecorderImpl(ScreenRecorderService* service) : service_(service) {}
  ~ScreenRecorderImpl() { stop(true); }

  bool requestPermission(QString*) { return true; }

  bool start(QScreen* screen, const QRect& screenRect, const QString& outputPath,
             int fps, bool showCursor, WId) {
    if (state_.load() != ScreenRecorderService::State::Stopped) return false;
    // A failed asynchronous start can leave an already-finished thread waiting
    // to be joined.  Join it before starting the next independent session.
    if (worker_.joinable()) worker_.join();
    if (!screen || screenRect.width() < 2 || screenRect.height() < 2) return false;
    const HMONITOR monitor = monitorForScreen(screen);
    if (!monitor) return false;

    outputPath_ = outputPath;
    gifRecording_ = outputPath_.endsWith(".gif", Qt::CaseInsensitive);
    logicalCrop_ = screenRect;
    logicalScreenSize_ = screen->geometry().size();
    fps_ = qBound(1, fps, 60);
    showCursor_ = showCursor;
    monitor_ = monitor;
    stopRequested_ = false;
    emittedFrame_ = false;
    failed_ = false;
    failureReported_ = false;
    frameIndex_ = 0;
    state_ = ScreenRecorderService::State::Starting;
    worker_ = std::thread([this] { run(); });
    return true;
  }

  void stop(bool destroying = false) {
    const auto oldState = state_.exchange(ScreenRecorderService::State::Stopping);
    if (oldState == ScreenRecorderService::State::Stopped) {
      if (worker_.joinable() && worker_.get_id() != std::this_thread::get_id()) worker_.join();
      state_ = ScreenRecorderService::State::Stopped;
      return;
    }
    stopRequested_ = true;
    wake_.notify_all();
    if (worker_.joinable() && worker_.get_id() != std::this_thread::get_id()) worker_.join();
    if (!destroying && oldState == ScreenRecorderService::State::Starting && !emittedFrame_) {
      emitQueued(&ScreenRecorderService::recordingCancelled);
    }
  }

  bool isRecording() const {
    return state_.load() == ScreenRecorderService::State::Recording;
  }
  bool isActive() const { return state_.load() != ScreenRecorderService::State::Stopped; }
  ScreenRecorderService::State state() const { return state_.load(); }

 private:
  void run() {
    HRESULT result = MFStartup(MF_VERSION);
    if (FAILED(result)) {
      fail(hresultMessage(QObject::tr("Unable to start Windows media services"), result));
      return;
    }
    bool mediaFoundationStarted = true;
    try {
      winrt::init_apartment(winrt::apartment_type::multi_threaded);
      if (!initializeCapture()) {
        cleanup();
        if (mediaFoundationStarted) MFShutdown();
        return;
      }

      state_ = ScreenRecorderService::State::Recording;
      emitQueued(&ScreenRecorderService::recordingStarted);
      const auto interval = std::chrono::microseconds(1'000'000 / fps_);
      auto nextFrameTime = std::chrono::steady_clock::now();
      while (!stopRequested_) {
        captureFrame();
        nextFrameTime += interval;
        std::unique_lock<std::mutex> lock(waitMutex_);
        wake_.wait_until(lock, nextFrameTime, [this] { return stopRequested_.load(); });
      }
      if (gifRecording_ && gifEncoder_ && !gifEncoder_->finish())
        fail(gifEncoder_->error());
      const bool validRecording = emittedFrame_ && !failed_;
      cleanup();
      MFShutdown();
      state_ = ScreenRecorderService::State::Stopped;
      if (validRecording) {
        const QString path = outputPath_;
        QMetaObject::invokeMethod(service_, [service = service_, path] {
          emit service->recordingFinished(path);
        }, Qt::QueuedConnection);
      } else if (!failed_) {
        emitQueued(&ScreenRecorderService::recordingCancelled);
      }
    } catch (const winrt::hresult_error& error) {
      cleanup();
      if (mediaFoundationStarted) MFShutdown();
      fail(QString::fromWCharArray(error.message().c_str()));
    } catch (...) {
      cleanup();
      if (mediaFoundationStarted) MFShutdown();
      fail(QObject::tr("Screen recording stopped because Windows capture failed."));
    }
  }

  bool initializeCapture() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    winrt::com_ptr<ID3D11Device> device;
    HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                       nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr,
                                       deviceContext_.put());
    if (result == DXGI_ERROR_UNSUPPORTED) {
      result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                 D3D11_SDK_VERSION, device.put(), nullptr, deviceContext_.put());
    }
    if (FAILED(result)) return fail(hresultMessage(QObject::tr("Unable to create a Direct3D device"), result));

    auto dxgiDevice = device.as<IDXGIDevice>();
    winrt::com_ptr<IInspectable> graphicsDevice;
    result = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), graphicsDevice.put());
    if (FAILED(result)) return fail(hresultMessage(QObject::tr("Unable to initialize Windows Graphics Capture"), result));
    direct3dDevice_ = graphicsDevice.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();

    auto factory = winrt::get_activation_factory<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>();
    auto interop = factory.as<IGraphicsCaptureItemInterop>();
    result = interop->CreateForMonitor(monitor_, winrt::guid_of<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem>(),
                                       reinterpret_cast<void**>(winrt::put_abi(captureItem_)));
    if (FAILED(result) || !captureItem_)
      return fail(hresultMessage(QObject::tr("Unable to select the display for recording"), result));

    const auto size = captureItem_.Size();
    if (logicalScreenSize_.width() <= 0 || logicalScreenSize_.height() <= 0)
      return fail(QObject::tr("Unable to determine the selected display size."));
    // Qt selection coordinates are device-independent; WGC textures use
    // physical monitor pixels. Derive each axis from the actual capture item
    // instead of assuming 100% DPI or a uniform virtual-desktop scale.
    const qreal scaleX = static_cast<qreal>(size.Width) / logicalScreenSize_.width();
    const qreal scaleY = static_cast<qreal>(size.Height) / logicalScreenSize_.height();
    crop_ = QRect(qRound(logicalCrop_.x() * scaleX),
                  qRound(logicalCrop_.y() * scaleY),
                  qRound(logicalCrop_.width() * scaleX),
                  qRound(logicalCrop_.height() * scaleY));
    if (crop_.x() < 0 || crop_.y() < 0 || crop_.right() >= size.Width || crop_.bottom() >= size.Height)
      return fail(QObject::tr("The selected recording area is outside this display."));
    // H.264 4:2:0 encoding requires even dimensions/offsets.
    crop_.setX(crop_.x() & ~1);
    crop_.setY(crop_.y() & ~1);
    crop_.setWidth(crop_.width() & ~1);
    crop_.setHeight(crop_.height() & ~1);
    if (crop_.width() < 2 || crop_.height() < 2)
      return fail(QObject::tr("The selected recording area is too small."));

    framePool_ = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
        direct3dDevice_, winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
        2, size);
    session_ = framePool_.CreateCaptureSession(captureItem_);
    try { session_.IsCursorCaptureEnabled(showCursor_); } catch (...) { /* Windows 10 before 2004 */ }
    session_.StartCapture();
    return gifRecording_ ? initializeGifEncoder() : initializeWriter();
  }

  bool initializeGifEncoder() {
    gifEncoder_ = std::make_unique<GifEncoder>(outputPath_, crop_.width(), crop_.height(), fps_);
    if (gifEncoder_->isReady()) return true;
    return fail(gifEncoder_->error());
  }

  bool initializeWriter() {
    const std::wstring path = outputPath_.toStdWString();
    HRESULT result = MFCreateSinkWriterFromURL(path.c_str(), nullptr, nullptr, writer_.put());
    if (FAILED(result)) return fail(hresultMessage(QObject::tr("Unable to create the MP4 file"), result));
    winrt::com_ptr<IMFMediaType> outputType;
    MFCreateMediaType(outputType.put());
    outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    outputType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(std::clamp<qint64>(
        static_cast<qint64>(crop_.width()) * crop_.height() * fps_ / 10, 12'000'000, 50'000'000)));
    outputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    setFrameSize(outputType.get(), crop_.width(), crop_.height());
    MFSetAttributeRatio(outputType.get(), MF_MT_FRAME_RATE, fps_, 1);
    result = writer_->AddStream(outputType.get(), &streamIndex_);
    if (FAILED(result)) return fail(hresultMessage(QObject::tr("Unable to configure the H.264 encoder"), result));

    winrt::com_ptr<IMFMediaType> inputType;
    MFCreateMediaType(inputType.put());
    inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_ARGB32);
    inputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    inputType->SetUINT32(MF_MT_DEFAULT_STRIDE,
                         static_cast<UINT32>(crop_.width() * 4));
    setFrameSize(inputType.get(), crop_.width(), crop_.height());
    MFSetAttributeRatio(inputType.get(), MF_MT_FRAME_RATE, fps_, 1);
    result = writer_->SetInputMediaType(streamIndex_, inputType.get(), nullptr);
    if (FAILED(result)) return fail(hresultMessage(QObject::tr("The installed H.264 encoder does not accept screen frames"), result));
    result = writer_->BeginWriting();
    if (FAILED(result)) return fail(hresultMessage(QObject::tr("Unable to begin MP4 encoding"), result));
    writerStarted_ = true;
    return true;
  }

  void captureFrame() {
    auto frame = framePool_.TryGetNextFrame();
    if (!frame) return;
    const auto contentSize = frame.ContentSize();
    if (contentSize.Width <= crop_.right() || contentSize.Height <= crop_.bottom()) {
      fail(QObject::tr("The display resolution changed during recording."));
      stopRequested_ = true;
      return;
    }
    auto texture = dxgiInterface<ID3D11Texture2D>(frame.Surface());
    if (!stagingTexture_) {
      D3D11_TEXTURE2D_DESC desc{};
      texture->GetDesc(&desc);
      desc.Width = crop_.width();
      desc.Height = crop_.height();
      desc.Usage = D3D11_USAGE_STAGING;
      desc.BindFlags = 0;
      desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      desc.MiscFlags = 0;
      const HRESULT result = dxgiInterface<ID3D11Device>(direct3dDevice_)->CreateTexture2D(
          &desc, nullptr, stagingTexture_.put());
      if (FAILED(result)) { fail(hresultMessage(QObject::tr("Unable to process a screen frame"), result)); stopRequested_ = true; return; }
    }
    const D3D11_BOX area{static_cast<UINT>(crop_.x()), static_cast<UINT>(crop_.y()), 0,
                         static_cast<UINT>(crop_.x() + crop_.width()),
                         static_cast<UINT>(crop_.y() + crop_.height()), 1};
    deviceContext_->CopySubresourceRegion(stagingTexture_.get(), 0, 0, 0, 0, texture.get(), 0, &area);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT mapResult = deviceContext_->Map(stagingTexture_.get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(mapResult)) return;
    if (gifRecording_)
      writeGifFrame(static_cast<const BYTE*>(mapped.pData), mapped.RowPitch);
    else
      writeFrame(static_cast<const BYTE*>(mapped.pData), mapped.RowPitch);
    deviceContext_->Unmap(stagingTexture_.get(), 0);
  }

  void writeFrame(const BYTE* source, UINT32 sourceStride) {
    const DWORD rowBytes = static_cast<DWORD>(crop_.width() * 4);
    const DWORD dataSize = rowBytes * crop_.height();
    winrt::com_ptr<IMFMediaBuffer> buffer;
    HRESULT result = MFCreateMemoryBuffer(dataSize, buffer.put());
    if (FAILED(result)) { fail(hresultMessage(QObject::tr("Unable to allocate a video frame"), result)); stopRequested_ = true; return; }
    BYTE* destination = nullptr;
    result = buffer->Lock(&destination, nullptr, nullptr);
    if (SUCCEEDED(result)) {
      // WGC/D3D textures are top-down, and the positive MF default stride
      // describes the same row order. Copy rows directly; reversing them here
      // would turn the encoded picture upside down.
      for (int row = 0; row < crop_.height(); ++row) {
        std::memcpy(destination + row * rowBytes,
                    source + row * sourceStride, rowBytes);
      }
      buffer->Unlock();
      buffer->SetCurrentLength(dataSize);
    }
    if (FAILED(result)) { fail(hresultMessage(QObject::tr("Unable to prepare a video frame"), result)); stopRequested_ = true; return; }
    winrt::com_ptr<IMFSample> sample;
    result = MFCreateSample(sample.put());
    if (SUCCEEDED(result)) result = sample->AddBuffer(buffer.get());
    const LONGLONG start = static_cast<LONGLONG>(frameIndex_) * 10'000'000 / fps_;
    const LONGLONG end = static_cast<LONGLONG>(frameIndex_ + 1) * 10'000'000 / fps_;
    if (SUCCEEDED(result)) result = sample->SetSampleTime(start);
    if (SUCCEEDED(result)) result = sample->SetSampleDuration(end - start);
    if (SUCCEEDED(result)) result = writer_->WriteSample(streamIndex_, sample.get());
    if (FAILED(result)) { fail(hresultMessage(QObject::tr("Unable to encode the screen frame"), result)); stopRequested_ = true; return; }
    ++frameIndex_;
    emittedFrame_ = true;
  }

  void writeGifFrame(const BYTE* source, UINT32 sourceStride) {
    if (!gifEncoder_ || !gifEncoder_->appendBgraFrame(source, static_cast<int>(sourceStride))) {
      fail(gifEncoder_ ? gifEncoder_->error() : QObject::tr("Unable to encode the GIF frame."));
      stopRequested_ = true;
      return;
    }
    ++frameIndex_;
    emittedFrame_ = true;
  }

  bool fail(const QString& message) {
    if (failureReported_.exchange(true)) return false;
    failed_ = true;
    state_ = ScreenRecorderService::State::Stopped;
    QMetaObject::invokeMethod(service_, [service = service_, message] { emit service->recordingFailed(message); }, Qt::QueuedConnection);
    return false;
  }

  void cleanup() {
    if (writerStarted_ && writer_) writer_->Finalize();
    writerStarted_ = false;
    writer_ = nullptr;
    gifEncoder_.reset();
    stagingTexture_ = nullptr;
    if (session_) session_.Close();
    if (framePool_) framePool_.Close();
    session_ = nullptr;
    framePool_ = nullptr;
    captureItem_ = nullptr;
    deviceContext_ = nullptr;
    direct3dDevice_ = nullptr;
  }

  void emitQueued(void (ScreenRecorderService::*signal)()) {
    QMetaObject::invokeMethod(service_, [service = service_, signal] { (service->*signal)(); }, Qt::QueuedConnection);
  }

  ScreenRecorderService* service_;
  std::atomic<ScreenRecorderService::State> state_{ScreenRecorderService::State::Stopped};
  std::atomic_bool stopRequested_{false};
  std::thread worker_;
  std::mutex waitMutex_;
  std::condition_variable wake_;
  HMONITOR monitor_ = nullptr;
  QRect logicalCrop_;
  QSize logicalScreenSize_;
  QRect crop_;
  QString outputPath_;
  int fps_ = 30;
  bool showCursor_ = true;
  bool gifRecording_ = false;
  bool emittedFrame_ = false;
  std::atomic_bool failed_{false};
  std::atomic_bool failureReported_{false};
  bool writerStarted_ = false;
  DWORD streamIndex_ = 0;
  quint64 frameIndex_ = 0;
  winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice direct3dDevice_{nullptr};
  winrt::Windows::Graphics::Capture::GraphicsCaptureItem captureItem_{nullptr};
  winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool framePool_{nullptr};
  winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr};
  winrt::com_ptr<ID3D11DeviceContext> deviceContext_;
  winrt::com_ptr<ID3D11Texture2D> stagingTexture_;
  winrt::com_ptr<IMFSinkWriter> writer_;
  std::unique_ptr<GifEncoder> gifEncoder_;
};

ScreenRecorderService::ScreenRecorderService(QObject* parent)
    : QObject(parent), impl_(std::make_unique<ScreenRecorderImpl>(this)) {}
ScreenRecorderService::~ScreenRecorderService() = default;
bool ScreenRecorderService::isRecording() const { return impl_->isRecording(); }
bool ScreenRecorderService::isActive() const { return impl_->isActive(); }
ScreenRecorderService::State ScreenRecorderService::state() const { return impl_->state(); }
bool ScreenRecorderService::requestScreenRecordingPermission(QString*) { return true; }
bool ScreenRecorderService::start(QScreen* screen, const QRect& rect, const QString& output,
                                  int fps, bool cursor, WId overlay) {
  return impl_->start(screen, rect, output, fps, cursor, overlay);
}
void ScreenRecorderService::stop() { impl_->stop(); }
