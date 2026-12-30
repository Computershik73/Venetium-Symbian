// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Chromium's sound out of the phone: streams of samples, each with a thread that
// asks the page for the next part when the phone has room for it.
#ifndef VENETIUM_SYMBIAN_MEDIA_VS_SOUND_H_
#define VENETIUM_SYMBIAN_MEDIA_VS_SOUND_H_

#include <memory>
#include <string>

#include "media/audio/fake_audio_manager.h"

namespace venetium {

// (What is recorded is silence: a page may not have the microphone here.)
class SoundManager : public media::FakeAudioManager {
 public:
  SoundManager(std::unique_ptr<media::AudioThread> thread, media::AudioLogFactory* log_factory);
  ~SoundManager() override;

  bool HasAudioOutputDevices() override { return true; }
  const std::string_view GetName() override { return "Symbian"; }
  media::AudioOutputStream* MakeLinearOutputStream(const media::AudioParameters& params, const LogCallback& log) override;
  media::AudioOutputStream* MakeLowLatencyOutputStream(const media::AudioParameters& params, const std::string& device,
                                                       const LogCallback& log) override;

 protected:
  media::AudioParameters GetPreferredOutputStreamParameters(const std::string& device,
                                                            const media::AudioParameters& input) override;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_MEDIA_VS_SOUND_H_
