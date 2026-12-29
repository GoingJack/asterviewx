#pragma once

#include "ScreenCaptureSource.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>

// One shared-mode WASAPI endpoint. Loopback uses the default render device,
// microphone the default capture device. No changes to endpoint volume, mute
// state, or default format are required.
class AudioEndpoint {
 public:
  QString open(AudioBlock::Input input);
  QString poll(std::vector<AudioBlock>& blocks);
  void close();
  quint64 receivedFrames() const { return receivedFrames_; }

 private:
  QString error(HRESULT code) const;
  float sample(const BYTE* data) const;

  AudioBlock::Input input_ = AudioBlock::System;
  winrt::com_ptr<IAudioClient> client_;
  winrt::com_ptr<IAudioCaptureClient> capture_;
  int rate_ = 0;
  int channels_ = 0;
  int bytes_ = 0;
  int align_ = 0;
  bool floating_ = false;
  qint64 offset_ = 0;
  quint64 receivedFrames_ = 0;
};
