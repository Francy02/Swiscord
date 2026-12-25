#pragma once

#include <sleepy_discord/sleepy_discord.h>
#include <switch.h>

#include <array>
#include <atomic>
#include <common/loop_thread.hpp>
#include <common/utils.hpp>
#include <map>
#include <mutex>
#include <shared_mutex>

#include "swiscord_client.hpp"
#include "sound_board.hpp"
#include "voice_mixer.hpp"

class SwiscordAudioPlayer {
 private:
  struct Buffer {
    AudioOutBuffer out{};
    bool queued = false;
  };

  // Several 20 ms buffers stay queued so the output never waits for the next.
  std::array<Buffer, 4> _buffers;
  void *_buffer_memory = nullptr;
  std::atomic<uint32_t> _late_refills{0};

  VoiceMixer _mixer;
  std::mutex _mixer_mutex;

  LoopThread<SwiscordAudioPlayer *> _player_thread;

  std::map<uint32_t, float> _ssrc_multipliers;
  mutable std::shared_mutex _ssrc_multipliers_mutex;

  friend void player_thread(SwiscordAudioPlayer *audio_player);

 public:
  SwiscordAudioPlayer();

  ~SwiscordAudioPlayer();

  void queue(std::vector<SleepyDiscord::AudioSample> &audio,
             const SleepyDiscord::AudioTransmissionDetails &details);

  void setSSRCMultiplier(uint32_t ssrc, float multiplier);
  float getSSRCMultiplier(uint32_t ssrc) const;

  bool isSpeaking(uint32_t ssrc) {
    std::scoped_lock lock(_mixer_mutex);
    return _mixer.speaking(ssrc);
  }
};
