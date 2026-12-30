// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/media/vs_sound.h"

#include <algorithm>
#include <atomic>
#include <utility>
#include <vector>

#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/threading/platform_thread.h"
#include "base/threading/simple_thread.h"
#include "base/time/time.h"
#include "media/audio/audio_io.h"
#include "media/audio/audio_manager_base.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_glitch_info.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_sample_types.h"
#include "venetium_symbian/shell/vs_app.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

// 46 ms at 44100: a phone asks for four of them ahead, and wakes 22 times a second.
constexpr int kFrames = 2048;

int RateFor(int rate) {
  for (int one : {8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000}) {
    if (rate == one) {
      return rate;
    }
  }
  return 44100;
}

class SoundStream : public media::AudioOutputStream, public base::DelegateSimpleThread::Delegate {
 public:
  SoundStream(media::AudioManagerBase* manager, const media::AudioParameters& params) : manager_(manager), params_(params) {}
  ~SoundStream() override = default;

  bool Open() override { return RateFor(params_.sample_rate()) == params_.sample_rate() && params_.channels() <= 2; }

  void Start(AudioSourceCallback* source) override {
    if (thread_) {
      return;
    }
    source_ = source;
    stop_ = false;
    thread_ = std::make_unique<base::DelegateSimpleThread>(
        this, "VsSound", base::SimpleThread::Options(base::ThreadType::kRealtimeAudio));
    thread_->Start();
  }

  void Stop() override {
    if (!thread_) {
      return;
    }
    stop_ = true;
    thread_->Join();
    thread_.reset();
    source_ = nullptr;
  }

  void SetVolume(double volume) override { volume_ = static_cast<int>(std::clamp(volume, 0.0, 1.0) * 256); }
  void GetVolume(double* volume) override { *volume = volume_ / 256.0; }
  void Flush() override {}
  void Close() override {
    Stop();
    manager_->ReleaseOutputStream(this);
  }

  // base::DelegateSimpleThread::Delegate: the stream's own thread.
  void Run() override {
    const int frames = params_.frames_per_buffer(), channels = params_.channels(), rate = params_.sample_rate();
    const long number = vs_syscall(VS_APP_sound_open, rate, channels, frames, 0, 0, 0);
    if (number <= 0) {
      LOG(WARNING) << "vs: no sound: " << number;
      PlayToNobody();
      return;
    }
    std::unique_ptr<media::AudioBus> bus = media::AudioBus::Create(params_);
    std::vector<int16_t> samples(static_cast<size_t>(frames) * channels);
    while (!stop_) {
      const long ahead = vs_syscall(VS_APP_sound_wait, number, 100, 0, 0, 0, 0);
      if (ahead == -11) {  // (EAGAIN: nothing in that time)
        continue;
      }
      if (ahead < 0) {
        LOG(WARNING) << "vs: the sound ends: " << ahead;
        source_->OnError(AudioSourceCallback::ErrorType::kUnknown);
        break;
      }
      const int got = source_->OnMoreData(BoundedDelay(base::Microseconds(static_cast<int64_t>(ahead) * 1000000 / rate)),
                                          base::TimeTicks::Now(), media::AudioGlitchInfo(), bus.get());
      if (got < frames) {
        bus->ZeroFramesPartial(got, frames - got);
      }
      bus->ToInterleaved<media::SignedInt16SampleTypeTraits>(frames, samples.data());
      if (vs_syscall(VS_APP_sound_write, number, reinterpret_cast<long>(samples.data()), volume_, 0, 0, 0) < 0) {
        base::PlatformThread::Sleep(base::Milliseconds(20));
      }
    }
    vs_syscall(VS_APP_sound_close, number, 0, 0, 0, 0, 0);
  }

 private:
  // The phone has none for us (a call, another program's): a film goes on without.
  void PlayToNobody() {
    std::unique_ptr<media::AudioBus> bus = media::AudioBus::Create(params_);
    base::TimeTicks next = base::TimeTicks::Now();
    while (!stop_) {
      source_->OnMoreData(base::TimeDelta(), base::TimeTicks::Now(), media::AudioGlitchInfo(), bus.get());
      next += params_.GetBufferDuration();
      base::PlatformThread::Sleep(std::max(base::TimeDelta(), next - base::TimeTicks::Now()));
    }
  }

  const raw_ptr<media::AudioManagerBase> manager_;
  const media::AudioParameters params_;
  raw_ptr<AudioSourceCallback> source_ = nullptr;
  std::unique_ptr<base::DelegateSimpleThread> thread_;
  std::atomic<bool> stop_{false};
  std::atomic<int> volume_{256};
};

}  // namespace

SoundManager::SoundManager(std::unique_ptr<media::AudioThread> thread, media::AudioLogFactory* log_factory)
    : FakeAudioManager(std::move(thread), log_factory) {}

SoundManager::~SoundManager() {
  Shutdown();
}

media::AudioOutputStream* SoundManager::MakeLinearOutputStream(const media::AudioParameters& params, const LogCallback& log) {
  return new SoundStream(this, params);
}

media::AudioOutputStream* SoundManager::MakeLowLatencyOutputStream(const media::AudioParameters& params,
                                                                   const std::string& device, const LogCallback& log) {
  return new SoundStream(this, params);
}

media::AudioParameters SoundManager::GetPreferredOutputStreamParameters(const std::string& device,
                                                                        const media::AudioParameters& input) {
  // (The film's own rate where the phone has it: to change it costs this processor
  // more than to unpack the sound.)
  const int rate = input.IsValid() ? RateFor(input.sample_rate()) : 44100;
  const media::ChannelLayoutConfig channels = input.IsValid() && input.channels() == 1 ? media::ChannelLayoutConfig::Mono()
                                                                                       : media::ChannelLayoutConfig::Stereo();
  return media::AudioParameters(media::AudioParameters::AUDIO_PCM_LOW_LATENCY, channels, rate, kFrames);
}

}  // namespace venetium
