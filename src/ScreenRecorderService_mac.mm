#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include "ScreenCaptureSource.h"

#include <QGuiApplication>
#include <QScreen>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace {

CGDirectDisplayID displayForScreen(QScreen* screen) {
  if (screen == QGuiApplication::primaryScreen()) return CGMainDisplayID();
  // Both Qt and CoreGraphics place the origin at the primary display's
  // top-left. Match the origin, even for two identical Retina panels.
  CGDirectDisplayID displays[32]{};
  uint32_t count = 0;
  CGGetActiveDisplayList(32, displays, &count);
  for (uint32_t i = 0; i < count; ++i) {
    const CGRect bounds = CGDisplayBounds(displays[i]);
    if (QPoint(qRound(bounds.origin.x), qRound(bounds.origin.y)) == screen->geometry().topLeft())
      return displays[i];
  }
  return kCGNullDirectDisplay;
}

CGWindowID windowNumber(WId id) {
  if (!id) return kCGNullWindowID;
  NSView* view = (__bridge NSView*)reinterpret_cast<void*>(id);
  return view.window ? CGWindowID(view.window.windowNumber) : kCGNullWindowID;
}

QString errorMessage(NSError* error, const QString& fallback) {
  return error ? QString::fromUtf8(error.localizedDescription.UTF8String) : fallback;
}

bool waitFor(dispatch_semaphore_t signal, int seconds = 10) {
  return dispatch_semaphore_wait(signal,
                                 dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC)) == 0;
}

// The delegate owns a shared state so even a late asynchronous completion
// after a timeout cannot access a destroyed capture worker.
struct AppleSamples {
  std::mutex mutex;
  QImage latest;
  std::vector<AudioBlock> audio;
  QString error;
  QRect crop;
  bool closed = false;

  void fail(const QString& reason) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!closed && error.isEmpty()) error = reason;
  }

  void submitVideo(CMSampleBufferRef sample) {
    CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(sample);
    if (!pixels) return;
    if (CVPixelBufferGetPixelFormatType(pixels) != kCVPixelFormatType_32BGRA ||
        int(CVPixelBufferGetWidth(pixels)) <= crop.right() ||
        int(CVPixelBufferGetHeight(pixels)) <= crop.bottom()) {
      fail(QObject::tr("The display resolution changed during recording."));
      return;
    }
    if (CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess)
      return;
    const auto* data = static_cast<const uchar*>(CVPixelBufferGetBaseAddress(pixels));
    const auto stride = CVPixelBufferGetBytesPerRow(pixels);
    QImage frame;
    if (data) {
      frame = QImage(data + crop.y() * stride + crop.x() * 4, crop.width(), crop.height(),
                     int(stride), QImage::Format_RGB32)
                  .copy();
    }
    CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
    std::lock_guard<std::mutex> lock(mutex);
    if (!closed && !frame.isNull()) latest = std::move(frame);
  }

  void submitAudio(CMSampleBufferRef sample, AudioBlock::Input input) {
    const auto* format = CMSampleBufferGetFormatDescription(sample);
    const auto* desc = format ? CMAudioFormatDescriptionGetStreamBasicDescription(format) : nullptr;
    const int frames = int(CMSampleBufferGetNumSamples(sample));
    if (frames <= 0) return;
    const auto unsupported =
        QObject::tr("Unsupported audio input. Check the input format or disable audio.");
    if (!desc || desc->mFormatID != kAudioFormatLinearPCM || !desc->mChannelsPerFrame ||
        desc->mSampleRate <= 0 || desc->mBytesPerFrame == 0 ||
        (desc->mFormatFlags & kAudioFormatFlagIsBigEndian)) {
      fail(unsupported);
      return;
    }
    const bool floating = desc->mFormatFlags & kAudioFormatFlagIsFloat;
    const bool planar = desc->mFormatFlags & kAudioFormatFlagIsNonInterleaved;
    const int bits = int(desc->mBitsPerChannel);
    if (floating ? bits != 32
                 : (!(desc->mFormatFlags & kAudioFormatFlagIsSignedInteger) ||
                    (bits != 16 && bits != 32))) {
      fail(unsupported);
      return;
    }
    const int channels = int(desc->mChannelsPerFrame);
    const size_t size = sizeof(AudioBufferList) + sizeof(AudioBuffer) * (channels - 1);
    std::vector<uchar> storage(size);
    auto* list = reinterpret_cast<AudioBufferList*>(storage.data());
    CMBlockBufferRef memory = nullptr;
    const OSStatus result = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
        sample, nullptr, list, size, kCFAllocatorDefault, kCFAllocatorDefault,
        kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment, &memory);
    if (result != noErr || list->mNumberBuffers < unsigned(planar ? channels : 1)) {
      if (memory) CFRelease(memory);
      fail(unsupported);
      return;
    }

    AudioBlock block;
    block.input = input;
    block.sampleRate = qRound(desc->mSampleRate);
    block.stereo.resize(size_t(frames) * 2);
    const auto pts = CMSampleBufferGetPresentationTimeStamp(sample);
    const auto now = CMClockGetTime(CMClockGetHostTimeClock());
    const double lag = CMTimeGetSeconds(CMTimeSubtract(now, pts));
    // ScreenCaptureKit and the default AVCaptureSession use host time. Some
    // USB interfaces use another clock; fall back to the packet duration.
    const double delay =
        std::isfinite(lag) && lag >= 0 && lag < 2 ? lag : double(frames) / block.sampleRate;
    block.startUs = captureTimeUs() - qRound64(delay * 1000000);
    for (int ch = 0; ch < 2; ++ch) {
      const int channel = std::min(ch, channels - 1);
      const auto& buffer = list->mBuffers[planar ? channel : 0];
      const size_t stride = desc->mBytesPerFrame;
      const size_t offset = planar ? 0 : channel * (bits / 8);
      if (!buffer.mData || buffer.mDataByteSize < frames * stride || offset + bits / 8 > stride) {
        if (memory) CFRelease(memory);
        fail(unsupported);
        return;
      }
      const auto* data = static_cast<const uchar*>(buffer.mData) + offset;
      for (int i = 0; i < frames; ++i) {
        auto& value = block.stereo[i * 2 + ch];
        const auto* src = data + i * stride;
        if (floating) {
          std::memcpy(&value, src, sizeof(value));
        } else if (bits == 16) {
          int16_t v;
          std::memcpy(&v, src, sizeof(v));
          value = v / 32768.0f;
        } else {
          int32_t v;
          std::memcpy(&v, src, sizeof(v));
          value = v / 2147483648.0f;
        }
      }
    }
    if (memory) CFRelease(memory);
    std::lock_guard<std::mutex> lock(mutex);
    if (!closed && audio.size() < 512) audio.push_back(std::move(block));
  }
};
}  // namespace

@interface AsterScreenDelegate
    : NSObject <SCStreamOutput, SCStreamDelegate, AVCaptureAudioDataOutputSampleBufferDelegate> {
 @public
  std::shared_ptr<AppleSamples> samples;
}
@end

@implementation AsterScreenDelegate
- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
  samples->fail(errorMessage(error, QObject::tr("Screen capture was interrupted.")));
}

- (void)stream:(SCStream*)stream
    didOutputSampleBuffer:(CMSampleBufferRef)sample
                   ofType:(SCStreamOutputType)type {
  if (!CMSampleBufferIsValid(sample) || !CMSampleBufferDataIsReady(sample)) return;
  if (type == SCStreamOutputTypeScreen) {
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (attachments && CFArrayGetCount(attachments)) {
      NSDictionary* values = (__bridge NSDictionary*)CFArrayGetValueAtIndex(attachments, 0);
      NSNumber* status = values[SCStreamFrameInfoStatus];
      if (status && status.integerValue != SCFrameStatusComplete) return;
    }
    samples->submitVideo(sample);
  } else if (@available(macOS 13.0, *)) {
    if (type == SCStreamOutputTypeAudio) samples->submitAudio(sample, AudioBlock::System);
  }
}

- (void)captureOutput:(AVCaptureOutput*)output
    didOutputSampleBuffer:(CMSampleBufferRef)sample
           fromConnection:(AVCaptureConnection*)connection {
  if (CMSampleBufferIsValid(sample) && CMSampleBufferDataIsReady(sample))
    samples->submitAudio(sample, AudioBlock::Microphone);
}
@end

namespace {

class AppleCapture final : public ScreenCaptureSource {
 public:
  AppleCapture(QScreen* screen, const QRect& area, const ScreenRecordOptions& options, WId overlay,
               WId toolbar)
      : display_(displayForScreen(screen)),
        screenSize_(screen->size()),
        area_(area),
        options_(options),
        overlay_(windowNumber(overlay)),
        toolbar_(windowNumber(toolbar)) {}

  QString open() override {
    @autoreleasepool {
      if (@available(macOS 12.3, *)) {
        return startCapture();
      }
      return QObject::tr("Screen recording requires macOS 12.3 or newer.");
    }
  }

  QString poll(QImage& image, std::vector<AudioBlock>& blocks) override {
    std::lock_guard<std::mutex> lock(samples_->mutex);
    image.swap(samples_->latest);
    blocks.swap(samples_->audio);
    return samples_->error;
  }

  void close() override {
    @autoreleasepool {
      {
        std::lock_guard<std::mutex> lock(samples_->mutex);
        samples_->closed = true;
      }
      if (mic_) {
        [micOutput_ setSampleBufferDelegate:nil queue:nullptr];
        [mic_ stopRunning];
        mic_ = nil;
        micOutput_ = nil;
      }
      if (@available(macOS 12.3, *)) {
        if (stream_) {
          dispatch_semaphore_t stopped = dispatch_semaphore_create(0);
          [stream_ stopCaptureWithCompletionHandler:^(NSError*) {
            dispatch_semaphore_signal(stopped);
          }];
          waitFor(stopped, 3);
          stream_ = nil;
        }
      }
      delegate_ = nil;
      queue_ = nullptr;
    }
  }

 private:
  QString startMicrophone() {
    const auto noMic =
        QObject::tr("Allow microphone access in System Settings or disable the microphone.");
    if (![[NSBundle mainBundle] objectForInfoDictionaryKey:@"NSMicrophoneUsageDescription"])
      return QObject::tr("Start AsterViewX from its app bundle to use the microphone.");
    const auto status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
    if (status == AVAuthorizationStatusNotDetermined) {
      dispatch_semaphore_t done = dispatch_semaphore_create(0);
      __block BOOL allowed = NO;
      [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio
                               completionHandler:^(BOOL granted) {
                                 allowed = granted;
                                 dispatch_semaphore_signal(done);
                               }];
      if (!waitFor(done, 30) || !allowed) return noMic;
    } else if (status != AVAuthorizationStatusAuthorized)
      return noMic;

    AVCaptureDevice* device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeAudio];
    if (!device)
      return QObject::tr("Microphone unavailable. Disable the microphone and try again.");
    NSError* error = nil;
    auto* input = [AVCaptureDeviceInput deviceInputWithDevice:device error:&error];
    mic_ = [[AVCaptureSession alloc] init];
    if (!input || ![mic_ canAddInput:input]) return errorMessage(error, noMic);
    [mic_ addInput:input];
    micOutput_ = [[AVCaptureAudioDataOutput alloc] init];
    micOutput_.audioSettings = @{
      AVFormatIDKey : @(kAudioFormatLinearPCM),
      AVLinearPCMBitDepthKey : @32,
      AVLinearPCMIsFloatKey : @(YES),
      AVLinearPCMIsBigEndianKey : @(NO)
    };
    if (![mic_ canAddOutput:micOutput_]) return noMic;
    [mic_ addOutput:micOutput_];
    [micOutput_ setSampleBufferDelegate:delegate_ queue:queue_];
    [mic_ startRunning];
    return mic_.isRunning ? QString() : noMic;
  }

  QString startCapture() API_AVAILABLE(macos(12.3)) {
    const bool system = options_.hasAudio() && options_.systemAudio;
    if (system) {
      if (@available(macOS 13.0, *)) {
        // Audio stream outputs were introduced in macOS 13.
      } else
        return QObject::tr("System audio requires macOS 13. Disable system audio and retry.");
    }
    dispatch_semaphore_t ready = dispatch_semaphore_create(0);
    __block SCShareableContent* content = nil;
    __block NSError* enumerationError = nil;
    [SCShareableContent
        getShareableContentExcludingDesktopWindows:NO
                               onScreenWindowsOnly:NO
                                 completionHandler:^(SCShareableContent* result, NSError* error) {
                                   content = result;
                                   enumerationError = error;
                                   dispatch_semaphore_signal(ready);
                                 }];
    if (!waitFor(ready)) return QObject::tr("Timed out while enumerating displays.");
    if (!content)
      return errorMessage(enumerationError, QObject::tr("Unable to enumerate displays."));
    SCDisplay* selected = nil;
    for (SCDisplay* display in content.displays) {
      if (display.displayID == display_) {
        selected = display;
        break;
      }
    }
    if (!selected) return QObject::tr("The selected display is no longer available.");
    NSMutableArray<SCWindow*>* excluded = [NSMutableArray array];
    for (SCWindow* window in content.windows) {
      if (window.windowID == overlay_ || window.windowID == toolbar_) [excluded addObject:window];
    }
    SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:selected
                                                      excludingWindows:excluded];
    CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display_);
    if (!mode) return QObject::tr("Unable to read the display mode.");
    const QSize pixels{int(CGDisplayModeGetPixelWidth(mode)),
                       int(CGDisplayModeGetPixelHeight(mode))};
    CGDisplayModeRelease(mode);
    samples_->crop = physicalArea(area_, screenSize_, pixels);
    if (samples_->crop.isEmpty()) return QObject::tr("Recording area too small.");

    SCStreamConfiguration* config = [[SCStreamConfiguration alloc] init];
    config.width = pixels.width();
    config.height = pixels.height();
    config.pixelFormat = kCVPixelFormatType_32BGRA;
    config.showsCursor = options_.showCursor;
    config.minimumFrameInterval = CMTimeMake(1, options_.frameRate());
    config.queueDepth = 4;
    if (@available(macOS 13.0, *)) {
      config.capturesAudio = system;
      if (system) {
        config.sampleRate = 48000;
        config.channelCount = 2;
      }
    }
    queue_ = dispatch_queue_create("com.asterviewx.capture", DISPATCH_QUEUE_SERIAL);
    delegate_ = [[AsterScreenDelegate alloc] init];
    delegate_->samples = samples_;
    if (options_.hasAudio() && options_.microphone) {
      const auto error = startMicrophone();
      if (!error.isEmpty()) return error;
    }

    stream_ = [[SCStream alloc] initWithFilter:filter configuration:config delegate:delegate_];
    NSError* error = nil;
    if (![stream_ addStreamOutput:delegate_
                             type:SCStreamOutputTypeScreen
               sampleHandlerQueue:queue_
                            error:&error])
      return errorMessage(error, QObject::tr("Unable to start display capture."));
    if (@available(macOS 13.0, *)) {
      if (system && ![stream_ addStreamOutput:delegate_
                                         type:SCStreamOutputTypeAudio
                           sampleHandlerQueue:queue_
                                        error:&error])
        return errorMessage(error, QObject::tr("System audio unavailable. Disable it and retry."));
    }
    dispatch_semaphore_t started = dispatch_semaphore_create(0);
    __block NSError* startError = nil;
    [stream_ startCaptureWithCompletionHandler:^(NSError* err) {
      startError = err;
      dispatch_semaphore_signal(started);
    }];
    if (!waitFor(started)) return QObject::tr("Timed out starting display capture.");
    return errorMessage(startError, {});
  }

  CGDirectDisplayID display_;
  QSize screenSize_;
  QRect area_;
  ScreenRecordOptions options_;
  CGWindowID overlay_, toolbar_;
  std::shared_ptr<AppleSamples> samples_ = std::make_shared<AppleSamples>();
  AsterScreenDelegate* delegate_ = nil;
  SCStream* stream_ = nil;
  AVCaptureSession* mic_ = nil;
  AVCaptureAudioDataOutput* micOutput_ = nil;
  dispatch_queue_t queue_ = nullptr;
};

}  // namespace

bool ScreenCaptureSource::checkPermission(QString* error) {
  if (@available(macOS 10.15, *)) {
    if (CGPreflightScreenCaptureAccess() || CGRequestScreenCaptureAccess()) return true;
    if (error) *error = QObject::tr("Allow screen recording in System Settings, then try again.");
    return false;
  }
  return true;
}

std::unique_ptr<ScreenCaptureSource> ScreenCaptureSource::create(QScreen* screen, const QRect& area,
                                                                 const ScreenRecordOptions& options,
                                                                 WId overlay, WId toolbar) {
  return std::make_unique<AppleCapture>(screen, area, options, overlay, toolbar);
}
