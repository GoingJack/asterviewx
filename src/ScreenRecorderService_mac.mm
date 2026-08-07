#include "ScreenRecorderService.h"
#include "GifEncoder.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <QMetaObject>
#include <QByteArray>
#include <QGuiApplication>
#include <QScreen>
#include <QUrl>
#include <QtMath>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace {
CGDirectDisplayID displayForScreen(QScreen* screen) {
  // Qt does not expose a stable CGDirectDisplayID. Match the primary screen
  // directly and otherwise use the display whose physical bounds best match.
  if (!screen || screen == QGuiApplication::primaryScreen()) return CGMainDisplayID();
  CGDirectDisplayID displays[32] = {};
  uint32_t count = 0;
  CGGetActiveDisplayList(32, displays, &count);
  const QSize wanted = screen->size() * screen->devicePixelRatio();
  for (uint32_t i = 0; i < count; ++i) {
    const CGRect bounds = CGDisplayBounds(displays[i]);
    if (qRound(bounds.size.width) == wanted.width() &&
        qRound(bounds.size.height) == wanted.height()) return displays[i];
  }
  return CGMainDisplayID();
}
}  // namespace

@interface AsterViewXScreenRecorderDelegate
    : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate, SCStreamOutput, SCStreamDelegate>
@property(nonatomic, assign) void* context;
@end

class ScreenRecorderImpl {
 public:
  explicit ScreenRecorderImpl(ScreenRecorderService* service) : service(service) {}
  ~ScreenRecorderImpl() { stop(true); }

  bool requestPermission(QString* error) {
    if (@available(macOS 10.15, *)) {
      if (CGPreflightScreenCaptureAccess()) return true;
      CGRequestScreenCaptureAccess();
    }
    if (error) *error = QObject::tr("Allow screen recording in System Settings, then try again.");
    return false;
  }

  bool start(QScreen* screen, const QRect& logicalRect, const QString& path, int fps,
             bool showCursor, WId excludedOverlayWindow) {
    if (state != ScreenRecorderService::State::Stopped) return false;
    if (!requestPermission(nullptr)) return false;

    outputPath = path;
    gifRecording = outputPath.endsWith(".gif", Qt::CaseInsensitive);
    const CGDirectDisplayID displayId = displayForScreen(screen);
    fps_ = qBound(1, fps, 60);
    logicalCropRect = logicalRect;
    logicalDisplaySize = screen ? screen->size() : logicalRect.size();
    queue = dispatch_queue_create("com.asterviewx.screen-recorder", DISPATCH_QUEUE_SERIAL);
    delegate = [[AsterViewXScreenRecorderDelegate alloc] init];
    delegate.context = this;
    overlayWindowNumber = 0;
    NSView* overlayView = reinterpret_cast<NSView*>(excludedOverlayWindow);
    if (overlayView.window) overlayWindowNumber = overlayView.window.windowNumber;
    state = ScreenRecorderService::State::Starting;
    cancelled = false;
    failureReported = false;
    captureWithScreenCaptureKit(displayId, fps_, showCursor);
    return true;
  }

  void captureWithScreenCaptureKit(CGDirectDisplayID displayId, int fps, bool showCursor) {
    if (@available(macOS 12.3, *)) {
      [SCShareableContent getShareableContentExcludingDesktopWindows:NO
                                               onScreenWindowsOnly:NO
                                                 completionHandler:^(SCShareableContent* content, NSError* error) {
        if (state != ScreenRecorderService::State::Starting) return;
        if (error || !content) { failAndCleanup(QObject::tr("Unable to enumerate display capture sources.")); return; }
        SCDisplay* selectedDisplay = nil;
        for (SCDisplay* display in content.displays) if (display.displayID == displayId) { selectedDisplay = display; break; }
        if (!selectedDisplay) { failAndCleanup(QObject::tr("The selected display is no longer available.")); return; }
        NSMutableArray<SCWindow*>* excluded = [NSMutableArray array];
        for (SCWindow* window in content.windows) if (window.windowID == overlayWindowNumber) [excluded addObject:window];
        SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:selectedDisplay excludingWindows:excluded];
        streamConfiguration = [[SCStreamConfiguration alloc] init];
        // Use CGDisplayMode's physical pixel
        // dimensions. SCDisplay's dimensions are not consistent across all
        // Retina/macOS combinations, so use the same source of truth here.
        CGDisplayModeRef displayMode = CGDisplayCopyDisplayMode(displayId);
        streamConfiguration.width = CGDisplayModeGetPixelWidth(displayMode);
        streamConfiguration.height = CGDisplayModeGetPixelHeight(displayMode);
        CGDisplayModeRelease(displayMode);
        // Keep the capture surface in NV12
        // and feed it directly to the hardware H.264 pipeline, instead of
        // converting BGRA on every frame.
        streamConfiguration.pixelFormat = gifRecording
            ? kCVPixelFormatType_32BGRA
            : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
        streamConfiguration.showsCursor = showCursor;
        streamConfiguration.minimumFrameInterval = CMTimeMake(1, qBound(1, fps, 60));
        streamConfiguration.queueDepth = 5;
        stream = [[SCStream alloc] initWithFilter:filter configuration:streamConfiguration delegate:delegate];
        [filter release];
        NSError* outputError = nil;
        if (![stream addStreamOutput:delegate type:SCStreamOutputTypeScreen sampleHandlerQueue:queue error:&outputError]) {
          failAndCleanup(QString::fromUtf8(outputError.localizedDescription.UTF8String)); return;
        }
        [stream startCaptureWithCompletionHandler:^(NSError* startError) {
          if (startError) { failAndCleanup(QString::fromUtf8(startError.localizedDescription.UTF8String)); return; }
          if (cancelled || state == ScreenRecorderService::State::Stopping) {
            [stream stopCaptureWithCompletionHandler:^(NSError*) {}];
            finishCancelled();
            return;
          }
          recording = true;
          state = ScreenRecorderService::State::Recording;
          QMetaObject::invokeMethod(service, [this] { emit service->recordingStarted(); }, Qt::QueuedConnection);
        }];
      }];
      return;
    }
    failAndCleanup(QObject::tr("ScreenCaptureKit requires macOS 12.3 or later."));
  }

  void append(CMSampleBufferRef sample) {
    if (state != ScreenRecorderService::State::Recording || stopping || !sample) return;
    CVImageBufferRef image = CMSampleBufferGetImageBuffer(sample);
    if (!image) return;
    // MP4 initialization is tracked by AVAssetWriter, while GIF has its own
    // encoder. Treating a GIF session as "no writer" recreated (and freed)
    // its encoder for every ScreenCaptureKit frame.
    if ((gifRecording && !gifEncoder) || (!gifRecording && !writer)) {
      NSError* error = nil;
      const int sourceWidth = static_cast<int>(CVPixelBufferGetWidth(image));
      const int sourceHeight = static_cast<int>(CVPixelBufferGetHeight(image));
      sourceFrameSize = QSize(sourceWidth, sourceHeight);
      // Derive pixel coordinates from the delivered frame, not an assumed
      // device-pixel ratio. This handles Retina scaling and display-specific
      // AVCapture output sizes consistently.
      const qreal scaleX = logicalDisplaySize.width() > 0
                               ? static_cast<qreal>(sourceWidth) / logicalDisplaySize.width() : 1.0;
      const qreal scaleY = logicalDisplaySize.height() > 0
                               ? static_cast<qreal>(sourceHeight) / logicalDisplaySize.height() : 1.0;
      cropRect = QRect(qRound(logicalCropRect.x() * scaleX), qRound(logicalCropRect.y() * scaleY),
                       qRound(logicalCropRect.width() * scaleX), qRound(logicalCropRect.height() * scaleY));
      const QRect frameRect(0, 0, sourceWidth, sourceHeight);
      cropRect = cropRect.intersected(frameRect);
      cropRect.setX(cropRect.x() & ~1);
      cropRect.setY(cropRect.y() & ~1);
      cropRect.setWidth(cropRect.width() & ~1);
      cropRect.setHeight(cropRect.height() & ~1);
      if (cropRect.width() < 2 || cropRect.height() < 2) {
        failAndStop(QObject::tr("The selected recording area is outside this display."));
        return;
      }
      if (gifRecording) {
        gifEncoder = std::make_unique<GifEncoder>(outputPath, cropRect.width(), cropRect.height(), fps_);
        if (!gifEncoder->isReady()) {
          failAndStop(gifEncoder->error());
          return;
        }
        gifEncoderStarted = true;
        writerStarted = true;
        copyGifFrame(image);
        startGifEncoderThread();
        return;
      }
      const QByteArray utf8Path = outputPath.toUtf8();
      NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:utf8Path.constData()]];
      writer = [[AVAssetWriter alloc] initWithURL:url fileType:AVFileTypeMPEG4 error:&error];
      if (!writer) {
        failAndStop(QString::fromUtf8(error.localizedDescription.UTF8String));
        return;
      }
      // 10 Mbps is visibly insufficient for Retina-sized desktop text. Scale
      // the bitrate with frame area/fps and keep a conservative ceiling for
      // reasonable file sizes (about 18 Mbps for 1440p30, 30 Mbps for 4K30).
      const qint64 pixelsPerSecond = static_cast<qint64>(cropRect.width()) *
                                      cropRect.height() * fps_;
      const int bitRate = static_cast<int>(std::clamp<qint64>(
          pixelsPerSecond / 10, 12'000'000, 50'000'000));
      NSDictionary* settings = @{
        AVVideoCodecKey : AVVideoCodecTypeH264,
        AVVideoWidthKey : @(cropRect.width()), AVVideoHeightKey : @(cropRect.height()),
        AVVideoCompressionPropertiesKey : @{
          AVVideoAverageBitRateKey : @(bitRate),
          AVVideoProfileLevelKey : AVVideoProfileLevelH264HighAutoLevel,
          AVVideoMaxKeyFrameIntervalKey : @(fps_ * 2),
          AVVideoAllowFrameReorderingKey : @NO
        }
      };
      inputWriter = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeVideo
                                                     outputSettings:settings];
      inputWriter.expectsMediaDataInRealTime = YES;
      if (![writer canAddInput:inputWriter]) {
        failAndStop(QObject::tr("Unable to initialize the MP4 encoder."));
        return;
      }
      [writer addInput:inputWriter];
      NSDictionary* attributes = @{
        (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
        (id)kCVPixelBufferWidthKey : @(cropRect.width()),
        (id)kCVPixelBufferHeightKey : @(cropRect.height()),
        (id)kCVPixelBufferIOSurfacePropertiesKey : @{}
      };
      pixelBufferAdaptor = [[AVAssetWriterInputPixelBufferAdaptor alloc]
          initWithAssetWriterInput:inputWriter sourcePixelBufferAttributes:attributes];
      [writer startWriting];
      [writer startSessionAtSourceTime:CMSampleBufferGetPresentationTimeStamp(sample)];
      writerStarted = true;
    } else if (sourceFrameSize != QSize(static_cast<int>(CVPixelBufferGetWidth(image)),
                                         static_cast<int>(CVPixelBufferGetHeight(image)))) {
      failAndStop(QObject::tr("The display resolution changed during recording."));
      return;
    }
    if (gifRecording) {
      // Match stellar-desktop: capture callbacks only refresh the latest
      // BGRA frame. A dedicated encoder thread samples that buffer at a fixed
      // rate, so static desktops still yield an animated, timed GIF.
      copyGifFrame(image);
    } else if (inputWriter.readyForMoreMediaData) {
      appendCroppedFrame(image, CMSampleBufferGetPresentationTimeStamp(sample));
    }
  }

  void copyGifFrame(CVPixelBufferRef source) {
    if (CVPixelBufferLockBaseAddress(source, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) {
      failAndStop(QObject::tr("Unable to process a recording frame."));
      return;
    }
    const auto* pixels = static_cast<const unsigned char*>(CVPixelBufferGetBaseAddress(source));
    const int sourceStride = static_cast<int>(CVPixelBufferGetBytesPerRow(source));
    QByteArray copy(cropRect.width() * cropRect.height() * 4, '\0');
    for (int row = 0; pixels && row < cropRect.height(); ++row) {
      std::memcpy(copy.data() + row * cropRect.width() * 4,
                  pixels + (cropRect.y() + row) * sourceStride + cropRect.x() * 4,
                  static_cast<size_t>(cropRect.width() * 4));
    }
    CVPixelBufferUnlockBaseAddress(source, kCVPixelBufferLock_ReadOnly);
    if (!pixels) { failAndStop(QObject::tr("Unable to process a recording frame.")); return; }
    {
      std::lock_guard<std::mutex> lock(gifFrameMutex);
      latestGifFrame = std::move(copy);
      hasGifFrame = true;
    }
    gifFrameReady.notify_one();
  }

  void startGifEncoderThread() {
    if (gifEncoderThread.joinable()) return;
    {
      std::lock_guard<std::mutex> lock(gifFrameMutex);
      stopGifEncoderThread = false;
      gifEncodingFailed = false;
      gifEncodingError.clear();
    }
    gifEncoderThread = std::thread([this] {
      const auto interval = std::chrono::microseconds(1'000'000 / qMax(1, fps_));
      auto nextFrame = std::chrono::steady_clock::now();
      std::unique_lock<std::mutex> lock(gifFrameMutex);
      while (!stopGifEncoderThread) {
        gifFrameReady.wait(lock, [this] { return stopGifEncoderThread || hasGifFrame; });
        if (stopGifEncoderThread) break;
        const QByteArray frame = latestGifFrame;
        lock.unlock();
        const bool encoded = gifEncoder && gifEncoder->appendBgraFrame(
            reinterpret_cast<const unsigned char*>(frame.constData()), cropRect.width() * 4);
        lock.lock();
        if (!encoded) {
          gifEncodingFailed = true;
          gifEncodingError = gifEncoder ? gifEncoder->error()
                                         : QObject::tr("Unable to encode the GIF frame.");
          break;
        }
        nextFrame += interval;
        gifFrameReady.wait_until(lock, nextFrame, [this] { return stopGifEncoderThread; });
      }
    });
  }

  bool stopGifEncodingThread() {
    {
      std::lock_guard<std::mutex> lock(gifFrameMutex);
      stopGifEncoderThread = true;
    }
    gifFrameReady.notify_one();
    if (gifEncoderThread.joinable()) gifEncoderThread.join();
    std::lock_guard<std::mutex> lock(gifFrameMutex);
    return !gifEncodingFailed;
  }

  void appendCroppedFrame(CVPixelBufferRef source, CMTime time) {
    CVPixelBufferRef destination = nullptr;
    const CVReturn createResult = CVPixelBufferCreate(
        kCFAllocatorDefault, cropRect.width(), cropRect.height(),
        kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, nullptr, &destination);
    if (createResult != kCVReturnSuccess || !destination) { failAndStop(QObject::tr("Unable to allocate a recording frame.")); return; }
    if (CVPixelBufferLockBaseAddress(source, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess ||
        CVPixelBufferLockBaseAddress(destination, 0) != kCVReturnSuccess) {
      CVPixelBufferRelease(destination); failAndStop(QObject::tr("Unable to process a recording frame.")); return;
    }
    const auto* sourceY = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(source, 0));
    const auto* sourceUV = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(source, 1));
    auto* destinationY = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(destination, 0));
    auto* destinationUV = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(destination, 1));
    const size_t sourceYStride = CVPixelBufferGetBytesPerRowOfPlane(source, 0);
    const size_t sourceUVStride = CVPixelBufferGetBytesPerRowOfPlane(source, 1);
    const size_t destinationYStride = CVPixelBufferGetBytesPerRowOfPlane(destination, 0);
    const size_t destinationUVStride = CVPixelBufferGetBytesPerRowOfPlane(destination, 1);
    const size_t rowBytes = static_cast<size_t>(cropRect.width());
    for (int row = 0; row < cropRect.height(); ++row) {
      memcpy(destinationY + row * destinationYStride,
             sourceY + (cropRect.y() + row) * sourceYStride + cropRect.x(),
             rowBytes);
    }
    for (int row = 0; row < cropRect.height() / 2; ++row)
      memcpy(destinationUV + row * destinationUVStride,
             sourceUV + (cropRect.y() / 2 + row) * sourceUVStride + cropRect.x(),
             rowBytes);
    CVPixelBufferUnlockBaseAddress(destination, 0);
    CVPixelBufferUnlockBaseAddress(source, kCVPixelBufferLock_ReadOnly);
    if (![pixelBufferAdaptor appendPixelBuffer:destination withPresentationTime:time])
      failAndStop(QObject::tr("Unable to encode a recording frame."));
    CVPixelBufferRelease(destination);
  }

  void stop(bool failed) {
    if (state == ScreenRecorderService::State::Stopped || stopping) return;
    stopping = true;
    const bool cancelledSession = !failed && !writerStarted;
    if (state == ScreenRecorderService::State::Starting) cancelled = true;
    state = ScreenRecorderService::State::Stopping;
    const bool hadWriter = writerStarted;
    recording = false;
    if (stream) [stream stopCaptureWithCompletionHandler:^(NSError*) {}];
    if (inputWriter) [inputWriter markAsFinished];
    auto finish = [this, failed, hadWriter, cancelledSession] {
      const QString path = outputPath;
      cleanup();
      if (!failed && !failureReported && hadWriter) {
        QMetaObject::invokeMethod(service, [service = service, path] { emit service->recordingFinished(path); }, Qt::QueuedConnection);
      } else if (cancelledSession) {
        QMetaObject::invokeMethod(service, [service = service] { emit service->recordingCancelled(); }, Qt::QueuedConnection);
      } else if (!failed) {
        fail(QObject::tr("No video frames were captured."));
      }
    };
    if (gifEncoderStarted) {
      const bool encoded = stopGifEncodingThread();
      const bool written = encoded && gifEncoder->finish();
      if (!written) fail(encoded ? gifEncoder->error() : gifEncodingError);
      finish();
    } else if (writerStarted && writer) {
      [writer finishWritingWithCompletionHandler:^{ finish(); }];
    } else {
      finish();
    }
  }

  void fail(const QString& message) {
    if (failureReported) return;
    failureReported = true;
    QMetaObject::invokeMethod(service, [service = service, message] { emit service->recordingFailed(message); }, Qt::QueuedConnection);
  }

  void failAndStop(const QString& message) { fail(message); stop(true); }
  void failAndCleanup(const QString& message) { fail(message); cleanup(); }
  void finishCancelled() {
    if (state == ScreenRecorderService::State::Stopped) return;
    cleanup();
    QMetaObject::invokeMethod(service, [service = service] { emit service->recordingCancelled(); }, Qt::QueuedConnection);
  }

  void streamStopped(NSError* error) {
    if (state == ScreenRecorderService::State::Stopped ||
        state == ScreenRecorderService::State::Stopping) return;
    const QString message = error
        ? QString::fromUtf8(error.localizedDescription.UTF8String)
        : QObject::tr("Screen capture stopped unexpectedly.");
    failAndStop(message);
  }

  void cleanup() {
    stopGifEncodingThread();
    {
      std::lock_guard<std::mutex> lock(gifFrameMutex);
      latestGifFrame.clear();
      hasGifFrame = false;
    }
    if (delegate) { delegate.context = nullptr; [delegate release]; delegate = nil; }
    if (stream) { [stream release]; stream = nil; }
    if (streamConfiguration) { [streamConfiguration release]; streamConfiguration = nil; }
    if (inputWriter) { [inputWriter release]; inputWriter = nil; }
    if (pixelBufferAdaptor) { [pixelBufferAdaptor release]; pixelBufferAdaptor = nil; }
    if (writer) { [writer release]; writer = nil; }
    gifEncoder.reset();
    if (output) { [output release]; output = nil; }
    if (input) { [input release]; input = nil; }
    if (session) { [session release]; session = nil; }
    queue = nullptr;
    writerStarted = false;
    gifEncoderStarted = false;
    gifRecording = false;
    stopping = false;
    recording = false;
    state = ScreenRecorderService::State::Stopped;
  }

  ScreenRecorderService* service;
  bool recording = false;
  bool stopping = false;
  bool writerStarted = false;
  bool gifEncoderStarted = false;
  bool gifRecording = false;
  bool cancelled = false;
  bool failureReported = false;
  ScreenRecorderService::State state = ScreenRecorderService::State::Stopped;
  int fps_ = 30;
  QString outputPath;
  QRect cropRect;
  QRect logicalCropRect;
  QSize logicalDisplaySize;
  QSize sourceFrameSize;
  AVCaptureSession* session = nil;
  AVCaptureScreenInput* input = nil;
  AVCaptureVideoDataOutput* output = nil;
  AVAssetWriter* writer = nil;
  AVAssetWriterInput* inputWriter = nil;
  AVAssetWriterInputPixelBufferAdaptor* pixelBufferAdaptor = nil;
  std::unique_ptr<GifEncoder> gifEncoder;
  QByteArray latestGifFrame;
  std::mutex gifFrameMutex;
  std::condition_variable gifFrameReady;
  std::thread gifEncoderThread;
  bool hasGifFrame = false;
  bool stopGifEncoderThread = false;
  bool gifEncodingFailed = false;
  QString gifEncodingError;
  AsterViewXScreenRecorderDelegate* delegate = nil;
  dispatch_queue_t queue = nullptr;
  CGWindowID overlayWindowNumber = 0;
  CGDirectDisplayID gifDisplayId = CGMainDisplayID();
  SCStream* stream = nil;
  SCStreamConfiguration* streamConfiguration = nil;
};

@implementation AsterViewXScreenRecorderDelegate
- (void)stream:(SCStream*)stream
didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
        ofType:(SCStreamOutputType)type API_AVAILABLE(macos(12.3)) {
  if (type != SCStreamOutputTypeScreen) return;
  auto* impl = static_cast<ScreenRecorderImpl*>(self.context);
  if (impl) impl->append(sampleBuffer);
}

- (void)captureOutput:(AVCaptureOutput*)output
    didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
           fromConnection:(AVCaptureConnection*)connection {
  Q_UNUSED(output);
  Q_UNUSED(connection);
  auto* impl = static_cast<ScreenRecorderImpl*>(self.context);
  if (impl) impl->append(sampleBuffer);
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error API_AVAILABLE(macos(12.3)) {
  Q_UNUSED(stream);
  auto* impl = static_cast<ScreenRecorderImpl*>(self.context);
  if (impl) impl->streamStopped(error);
}
@end

ScreenRecorderService::ScreenRecorderService(QObject* parent)
    : QObject(parent), impl_(std::make_unique<ScreenRecorderImpl>(this)) {}
ScreenRecorderService::~ScreenRecorderService() = default;
bool ScreenRecorderService::isRecording() const { return impl_->recording; }
bool ScreenRecorderService::isActive() const { return impl_->state != State::Stopped; }
ScreenRecorderService::State ScreenRecorderService::state() const { return impl_->state; }
bool ScreenRecorderService::requestScreenRecordingPermission(QString* error) {
  return impl_->requestPermission(error);
}
bool ScreenRecorderService::start(QScreen* screen, const QRect& rect,
                                  const QString& outputPath, int fps, bool showCursor,
                                  WId excludedOverlayWindow) {
  return impl_->start(screen, rect, outputPath, fps, showCursor, excludedOverlayWindow);
}
void ScreenRecorderService::stop() { impl_->stop(false); }
