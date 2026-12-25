#include <malloc.h>

#include <common/logger.hpp>
#include <cstring>
#include <swiscord/swiscord_audio_player.hpp>

namespace {
void drain_released_audout_buffers() {
  for (int i = 0; i < 32; ++i) {
    uint32_t released_count = 0;
    AudioOutBuffer *released_buf = nullptr;
    Result rc = audoutGetReleasedAudioOutBuffer(&released_buf, &released_count);
    if (R_FAILED(rc) || (released_count == 0 && released_buf == nullptr)) {
      break;
    }
  }
}
}  // namespace

void player_thread(SwiscordAudioPlayer *audio_player) {
  auto release = [audio_player](const AudioOutBuffer *released) {
    for (auto &buffer : audio_player->_buffers) {
      if (&buffer.out == released) buffer.queued = false;
    }
  };

  AudioOutBuffer *released = nullptr;
  uint32_t count = 0;
  if (R_SUCCEEDED(audoutWaitPlayFinish(&released, &count, 100000000ULL)) &&
      count > 0) {
    release(released);
  }
  // One event can cover more than one finished buffer.
  for (size_t i = 0; i < audio_player->_buffers.size(); ++i) {
    released = nullptr;
    count = 0;
    if (R_FAILED(audoutGetReleasedAudioOutBuffer(&released, &count)) ||
        count == 0) {
      break;
    }
    release(released);
  }

  size_t free_buffers = 0;
  for (const auto &buffer : audio_player->_buffers) {
    free_buffers += !buffer.queued;
  }
  if (free_buffers == audio_player->_buffers.size()) {
    ++audio_player->_late_refills;
  }

  for (auto &buffer : audio_player->_buffers) {
    if (!audio_player->_player_thread.isActive()) return;
    if (buffer.queued) continue;

    {
      std::scoped_lock lock(audio_player->_mixer_mutex);
      audio_player->_mixer.mix(
          static_cast<int16_t *>(buffer.out.buffer), [&](uint32_t ssrc) {
            return audio_player->getSSRCMultiplier(ssrc);
          });
    }
    sound_board().mix(static_cast<int16_t *>(buffer.out.buffer),
                      VoiceMixer::frame_samples / VoiceMixer::channels);
    armDCacheFlush(buffer.out.buffer, Utils::opus_framesize_bytes);
    buffer.queued = R_SUCCEEDED(audoutAppendAudioOutBuffer(&buffer.out));
    if (!buffer.queued) {
      svcSleepThread(20000000);
      return;
    }
  }
}

// Above the network threads: a late refill is audible, a late packet is not.
SwiscordAudioPlayer::SwiscordAudioPlayer()
    : _player_thread(this, player_thread, 0x8000, true, 0x28) {
  static_assert(VoiceMixer::frame_samples * sizeof(int16_t) ==
                Utils::opus_framesize_bytes);
  audoutStopAudioOut();
  drain_released_audout_buffers();

  Result rc = audoutStartAudioOut();
  Logger::write("SwiscordAudioPlayer: audoutStartAudioOut() returned 0x%x\n", rc);

  const size_t buffer_size = (Utils::opus_framesize_bytes + 0xfff) & ~0xfff;
  const size_t memory_size = buffer_size * _buffers.size();
  _buffer_memory = memalign(0x1000, memory_size);
  if (!_buffer_memory) {
    Logger::write("SwiscordAudioPlayer: not enough memory\n");
    return;
  }
  std::memset(_buffer_memory, 0, memory_size);

  for (size_t i = 0; i < _buffers.size(); ++i) {
    AudioOutBuffer &out = _buffers[i].out;
    out.next = nullptr;
    out.buffer = static_cast<uint8_t *>(_buffer_memory) + i * buffer_size;
    out.buffer_size = buffer_size;
    out.data_size = Utils::opus_framesize_bytes;
    out.data_offset = 0;
    // Start with silence, the player thread refills from here on.
    _buffers[i].queued = R_SUCCEEDED(audoutAppendAudioOutBuffer(&out));
  }
  _player_thread.start();
}

SwiscordAudioPlayer::~SwiscordAudioPlayer() {
  Logger::write("SwiscordAudioPlayer: Releasing audio receiver\n");
  _player_thread.stop([]() {
    Result rc = audoutStopAudioOut();
    Logger::write("SwiscordAudioPlayer: audoutStopAudioOut() returned 0x%x\n", rc);
  });
  drain_released_audout_buffers();

  const VoiceMixer::Stats &stats = _mixer.stats();
  Logger::write(
      "SwiscordAudioPlayer: packets=%u starts=%u gaps=%u trims=%u late=%u\n",
      stats.packets, stats.starts, stats.gaps, stats.trims,
      _late_refills.load());

  free(_buffer_memory);
}

void SwiscordAudioPlayer::queue(
    std::vector<SleepyDiscord::AudioSample> &audio,
    const SleepyDiscord::AudioTransmissionDetails &details) {
  std::scoped_lock lock(_mixer_mutex);
  _mixer.push(details.ssrc(), audio.data(), audio.size());
}

void SwiscordAudioPlayer::setSSRCMultiplier(uint32_t ssrc, float multiplier) {
  std::unique_lock lock(_ssrc_multipliers_mutex);
  _ssrc_multipliers[ssrc] = multiplier;
}

float SwiscordAudioPlayer::getSSRCMultiplier(uint32_t ssrc) const {
  std::shared_lock lock(_ssrc_multipliers_mutex);
  auto it = _ssrc_multipliers.find(ssrc);
  if (it != _ssrc_multipliers.end()) {
    return it->second;
  }
  return 1;
}
