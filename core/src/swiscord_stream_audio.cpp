#include <opus/opus.h>

#include <common/logger.hpp>
#include <cstdlib>
#include <swiscord/swiscord_game_video.hpp>
#include <swiscord/swiscord_stream_audio.hpp>

namespace {
uint64_t nowUs() { return armTicksToNs(armGetSystemTick()) / 1000; }

// libnx's grcdTransfer shares one session: a blocked video read would hold it.
Result readBlock(Service *service, void *data, size_t room, u32 *size,
                 u64 *stamp) {
  struct {
    u32 frames, size;
    u64 stamp;
  } out{};
  const u32 stream = GrcStream_Audio;
  const Result rc = serviceDispatchInOut(
      service, 2, stream, out,
      .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
      .buffers = {{data, room}});
  *size = out.size;
  *stamp = out.stamp;
  return rc;
}
}  // namespace

SwiscordStreamAudio &SwiscordStreamAudio::instance() {
  static SwiscordStreamAudio audio;
  return audio;
}

SwiscordStreamAudio::SwiscordStreamAudio() {
  mutexInit(&_lock);
  condvarInit(&_wake);
  mutexInit(&_queue_lock);
  condvarInit(&_queue_wake);
}

bool SwiscordStreamAudio::start(Sink sink) {
  if (!_encoder) {
    int error = 0;
    _encoder = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &error);
    if (!_encoder || error) {
      Logger::write("Game audio: encoder error %d\n", error);
      _encoder = nullptr;
      return false;
    }
    opus_encoder_ctl(_encoder, OPUS_SET_BITRATE(128000));
    opus_encoder_ctl(_encoder, OPUS_SET_COMPLEXITY(4));
  }
  if (!_thread_ok) {
    // Reading comes before everything else of the stream. The stack of the
    // other one is for Opus and DAVE.
    Result rc = threadCreate(&_thread, readerEntry, this, nullptr, 0x4000, 0x29, -2);
    if (R_SUCCEEDED(rc)) {
      rc = threadCreate(&_sender, senderEntry, this, nullptr, 0x20000, 0x2C, -2);
      if (R_FAILED(rc)) threadClose(&_thread);
    }
    if (R_FAILED(rc)) {
      Logger::write("Game audio: threadCreate 0x%x\n", rc);
      return false;
    }
    _thread_ok = true;
    threadStart(&_thread);
    threadStart(&_sender);
  }
  mutexLock(&_lock);
  _reads = _sent = _errors = _last_error = _max_ms = _peak = 0;
  _lost = _max_queue = _read_gap_ms = 0;
  mutexLock(&_queue_lock);
  _first = _count = 0;
  mutexUnlock(&_queue_lock);
  opus_encoder_ctl(_encoder, OPUS_RESET_STATE);
  _feed.start(
      [this](const int16_t *pcm, uint8_t *out, int capacity) {
        return static_cast<int>(opus_encode(
            _encoder, pcm, Swiscord::GameAudioFeed::kFrame, out, capacity));
      },
      std::move(sink));
  _active = true;
  condvarWakeAll(&_wake);
  mutexUnlock(&_lock);
  Logger::write("Game audio: started\n");
  return true;
}

void SwiscordStreamAudio::stop() {
  mutexLock(&_lock);
  const bool active = _feed.active();
  _active = false;
  _feed.stop();
  mutexLock(&_queue_lock);  // before the reader takes the memory away
  _count = 0;
  condvarWakeAll(&_queue_wake);
  mutexUnlock(&_queue_lock);
  condvarWakeAll(&_wake);
  mutexUnlock(&_lock);
  if (active) logStats();
}

void SwiscordStreamAudio::logStats() {
  mutexLock(&_lock);
  const unsigned dropped = _feed.dropped(), jumps = _feed.jumps();
  mutexUnlock(&_lock);
  Logger::write("Game audio: read=%u sent=%u lost=%u dropped=%u jumps=%u peak=%u "
                "max=%ums read_gap=%ums queue=%u errors=%u rc=0x%x\n",
                _reads.load(), _sent.load(), _lost.load(), dropped, jumps,
                _peak.exchange(0), _max_ms.exchange(0), _read_gap_ms.exchange(0),
                _max_queue.exchange(0), _errors.load(), _last_error.load());
}

void SwiscordStreamAudio::readerEntry(void *self) {
  static_cast<SwiscordStreamAudio *>(self)->reader();
}

void SwiscordStreamAudio::senderEntry(void *self) {
  static_cast<SwiscordStreamAudio *>(self)->sender();
}

void SwiscordStreamAudio::reader() {
  uint8_t *spare = nullptr;
  Service service{};
  bool open = false;
  uint64_t last = 0;
  for (;;) {
    if (!_active) {
      last = 0;
      if (open) serviceClose(&service);
      open = false;
      std::free(spare);
      spare = nullptr;
      mutexLock(&_lock);  // the sender reads this memory under it
      if (!_active) {
        std::free(_memory);
        _memory = nullptr;
      }
      while (!_active) condvarWait(&_wake, &_lock);
      mutexUnlock(&_lock);
    }

    // The video reader starts the recorder: wait for it.
    if (!SwiscordGameVideo::instance().hasVideo()) {
      svcSleepThread(20000000);
      continue;
    }
    Result rc = 0;
    if (!_memory) {
      mutexLock(&_lock);
      _memory = static_cast<uint8_t *>(aligned_alloc(kBlock, kBlock * kBlocks));
      mutexUnlock(&_lock);
    }
    if (!spare) spare = static_cast<uint8_t *>(aligned_alloc(kBlock, kBlock));
    const bool ready = _memory && spare;
    if (ready && !open) {
      rc = smGetService(&service, "grc:d");
      open = R_SUCCEEDED(rc);
    }

    // Straight into the queue: nobody else touches a place that is not counted.
    mutexLock(&_queue_lock);
    const bool full = _count == kBlocks;
    const uint32_t place = (_first + _count) % kBlocks;
    mutexUnlock(&_queue_lock);
    uint8_t *memory = !ready || full ? spare : _memory + place * kBlock;
    u32 size = 0;
    u64 stamp = 0;
    if (open && ready) rc = readBlock(&service, memory, kBlock, &size, &stamp);
    if (!open || !ready || R_FAILED(rc) || !size || size > kBlock || size % 4) {
      if (!_errors++) Logger::write("Game audio: read failed 0x%x size=%u\n", rc, size);
      _last_error = rc;
      svcSleepThread(100000000);
      continue;
    }
    ++_reads;
    const uint64_t now = nowUs();
    if (last && (now - last) / 1000 > _read_gap_ms) _read_gap_ms = (now - last) / 1000;
    last = now;
    if (full) {
      ++_lost;
      continue;
    }
    mutexLock(&_queue_lock);
    // After a stop() and a start() the places are counted from the beginning.
    if (_active && (_first + _count) % kBlocks == place && _count < kBlocks) {
      _blocks[place] = {size, stamp};
      ++_count;
      if (_count > _max_queue) _max_queue = _count;
      condvarWakeOne(&_queue_wake);
    }
    mutexUnlock(&_queue_lock);
  }
}

void SwiscordStreamAudio::sender() {
  uint64_t due = 0;
  for (;;) {
    mutexLock(&_queue_lock);
    if (!_count) {
      const uint64_t now = nowUs();
      if (!due)
        condvarWait(&_queue_wake, &_queue_lock);
      else if (due > now)
        condvarWaitTimeout(&_queue_wake, &_queue_lock, (due - now) * 1000);
    }
    mutexUnlock(&_queue_lock);

    // The feed first, as in the video: never an old block for a new stream.
    mutexLock(&_lock);
    mutexLock(&_queue_lock);
    const bool taken = _count > 0;
    const uint32_t place = _first;
    const Block block = _blocks[place];
    mutexUnlock(&_queue_lock);
    const uint64_t start = nowUs();
    if (taken && _memory) {
      const auto *pcm = reinterpret_cast<const int16_t *>(_memory + place * kBlock);
      uint32_t peak = _peak;
      for (size_t i = 0; i < block.size / sizeof(int16_t); i += 8) {
        const uint32_t level = static_cast<uint32_t>(std::abs(static_cast<int>(pcm[i])));
        if (level > peak) peak = level;
      }
      _peak = peak;
      _feed.onBlock(pcm, block.size / 4, block.stamp,
                    SwiscordGameVideo::instance().clock(), start);
      // Only now its place can be written again.
      mutexLock(&_queue_lock);
      if (_count) {
        _first = (_first + 1) % kBlocks;
        --_count;
      }
      mutexUnlock(&_queue_lock);
    } else {
      _feed.flush(start);
    }
    due = _feed.due();
    _sent = _feed.sent();
    const uint32_t ms = static_cast<uint32_t>((nowUs() - start) / 1000);
    if (ms > _max_ms) _max_ms = ms;
    mutexUnlock(&_lock);
  }
}
