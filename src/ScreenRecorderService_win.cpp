#include "ScreenCaptureSource.h"
#include "AudioEndpoint_win.h"

#include <Windows.Graphics.Capture.Interop.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3d11.h>
#include <winrt/base.h>

#include <QGuiApplication>
#include <QOperatingSystemVersion>
#include <QScreen>

#include <cstring>

namespace {

struct __declspec(uuid("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1")) IDirect3DDxgiInterfaceAccess
    : IUnknown {
  virtual HRESULT __stdcall GetInterface(REFIID iid, void** object) = 0;
};

template <typename T>
winrt::com_ptr<T> dxgiInterface(const winrt::Windows::Foundation::IInspectable& object) {
  auto access = object.as<IDirect3DDxgiInterfaceAccess>();
  winrt::com_ptr<T> result;
  winrt::check_hresult(access->GetInterface(winrt::guid_of<T>(), result.put_void()));
  return result;
}

extern "C" HRESULT __stdcall CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice* dxgiDevice,
                                                                  IInspectable** graphicsDevice);

QString hresultMessage(const QString& prefix, HRESULT result) {
  return QString("%1 (0x%2)")
      .arg(prefix)
      .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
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
          MONITORINFOEXW info{};
          info.cbSize = sizeof(info);
          if (GetMonitorInfoW(monitor, &info) &&
              QString::fromWCharArray(info.szDevice)
                      .compare(lookup->deviceName, Qt::CaseInsensitive) == 0) {
            lookup->result = monitor;
            return FALSE;
          }
          return TRUE;
        },
        reinterpret_cast<LPARAM>(&lookup));
    if (lookup.result) return lookup.result;
  }
  const QRect geometry = screen ? screen->geometry() : QGuiApplication::primaryScreen()->geometry();
  const POINT center{geometry.x() + geometry.width() / 2, geometry.y() + geometry.height() / 2};
  return MonitorFromPoint(center, MONITOR_DEFAULTTONULL);
}

class WindowsCapture final : public ScreenCaptureSource {
 public:
  WindowsCapture(QScreen* screen, const QRect& rect, const ScreenRecordOptions& options)
      : monitor_(monitorForScreen(screen)),
        logicalCrop_(rect),
        logicalScreenSize_(screen->size()),
        options_(options) {}

  QString open() override {
    if (!monitor_) return QObject::tr("Unable to locate this display.");
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    comReady_ = true;
    if (options_.hasAudio() && options_.systemAudio) {
      const QString error = system_.open(AudioBlock::System);
      if (!error.isEmpty()) return error;
    }
    if (options_.hasAudio() && options_.microphone) {
      const QString error = microphone_.open(AudioBlock::Microphone);
      if (!error.isEmpty()) return error;
    }
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    winrt::com_ptr<ID3D11Device> device;
    HRESULT result =
        D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0,
                          D3D11_SDK_VERSION, device.put(), nullptr, deviceContext_.put());
    if (result == DXGI_ERROR_UNSUPPORTED) {
      result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                 D3D11_SDK_VERSION, device.put(), nullptr, deviceContext_.put());
    }
    if (FAILED(result))
      return hresultMessage(QObject::tr("Unable to create a Direct3D device"), result);

    auto dxgiDevice = device.as<IDXGIDevice>();
    winrt::com_ptr<IInspectable> graphicsDevice;
    result = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), graphicsDevice.put());
    if (FAILED(result))
      return hresultMessage(QObject::tr("Unable to initialize Windows Graphics Capture"), result);
    direct3dDevice_ =
        graphicsDevice.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();

    auto factory =
        winrt::get_activation_factory<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>();
    auto interop = factory.as<IGraphicsCaptureItemInterop>();
    result = interop->CreateForMonitor(
        monitor_, winrt::guid_of<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem>(),
        reinterpret_cast<void**>(winrt::put_abi(captureItem_)));
    if (FAILED(result) || !captureItem_)
      return hresultMessage(QObject::tr("Unable to select the display for recording"), result);

    const auto size = captureItem_.Size();
    crop_ = physicalArea(logicalCrop_, logicalScreenSize_, QSize(size.Width, size.Height));
    if (crop_.width() < 2 || crop_.height() < 2)
      return QObject::tr("The selected recording area is too small.");

    framePool_ = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
        direct3dDevice_,
        winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
    session_ = framePool_.CreateCaptureSession(captureItem_);
    try {
      session_.IsCursorCaptureEnabled(options_.showCursor);
    } catch (...) { /* Windows 10 before 2004 */
    }
    session_.StartCapture();
    return {};
  }

  QString poll(QImage& image, std::vector<AudioBlock>& blocks) override {
    QString error = system_.poll(blocks);
    if (!error.isEmpty()) return error;
    error = microphone_.poll(blocks);
    if (!error.isEmpty()) return error;
    auto frame = framePool_.TryGetNextFrame();
    if (!frame) return {};
    // Consume any queued older frame at low output rates, e.g. a 10 fps GIF.
    if (auto newer = framePool_.TryGetNextFrame()) frame = std::move(newer);
    const auto contentSize = frame.ContentSize();
    if (contentSize.Width <= crop_.right() || contentSize.Height <= crop_.bottom()) {
      return QObject::tr("The display resolution changed during recording.");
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
      const HRESULT result = dxgiInterface<ID3D11Device>(direct3dDevice_)
                                 ->CreateTexture2D(&desc, nullptr, stagingTexture_.put());
      if (FAILED(result))
        return hresultMessage(QObject::tr("Unable to process a screen frame"), result);
    }
    const D3D11_BOX area{static_cast<UINT>(crop_.x()),
                         static_cast<UINT>(crop_.y()),
                         0,
                         static_cast<UINT>(crop_.x() + crop_.width()),
                         static_cast<UINT>(crop_.y() + crop_.height()),
                         1};
    deviceContext_->CopySubresourceRegion(stagingTexture_.get(), 0, 0, 0, 0, texture.get(), 0,
                                          &area);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT mapResult =
        deviceContext_->Map(stagingTexture_.get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(mapResult))
      return hresultMessage(QObject::tr("Unable to map screen pixels"), mapResult);
    image = QImage(static_cast<const uchar*>(mapped.pData), crop_.width(), crop_.height(),
                   static_cast<int>(mapped.RowPitch), QImage::Format_RGB32)
                .copy();
    deviceContext_->Unmap(stagingTexture_.get(), 0);
    return image.isNull() ? QObject::tr("Unable to copy a screen frame.") : QString();
  }

  void close() override {
    if (!comReady_) return;
    system_.close();
    microphone_.close();
    stagingTexture_ = nullptr;
    try {
      if (session_) session_.Close();
      if (framePool_) framePool_.Close();
    } catch (const winrt::hresult_error&) {
      // The display may have been disconnected during capture.
    }
    session_ = nullptr;
    framePool_ = nullptr;
    captureItem_ = nullptr;
    deviceContext_ = nullptr;
    direct3dDevice_ = nullptr;
    winrt::uninit_apartment();
    comReady_ = false;
  }

 private:
  AudioEndpoint system_, microphone_;
  bool comReady_ = false;
  HMONITOR monitor_ = nullptr;
  QRect logicalCrop_;
  QSize logicalScreenSize_;
  QRect crop_;
  ScreenRecordOptions options_;
  winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice direct3dDevice_{nullptr};
  winrt::Windows::Graphics::Capture::GraphicsCaptureItem captureItem_{nullptr};
  winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool framePool_{nullptr};
  winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr};
  winrt::com_ptr<ID3D11DeviceContext> deviceContext_;
  winrt::com_ptr<ID3D11Texture2D> stagingTexture_;
};

}  // namespace

bool ScreenCaptureSource::checkPermission(QString*) {
  return true;
}

bool ScreenCaptureSource::excludeWindows(WId overlay, WId toolbar) {
  // Older versions fall back to WDA_MONITOR, which would leave a black box.
  if (QOperatingSystemVersion::current().microVersion() < 19041) return false;
  for (WId window : {overlay, toolbar}) {
    if (window && !SetWindowDisplayAffinity(reinterpret_cast<HWND>(window), WDA_EXCLUDEFROMCAPTURE))
      return false;
  }
  return true;
}

std::unique_ptr<ScreenCaptureSource> ScreenCaptureSource::create(QScreen* screen, const QRect& area,
                                                                 const ScreenRecordOptions& options,
                                                                 WId overlay, WId toolbar) {
  // The UI checks this before capturing so it can hide the controls if
  // exclusion isn't supported. Also cover callers that supply their own UI.
  excludeWindows(overlay, toolbar);
  return std::make_unique<WindowsCapture>(screen, area, options);
}
