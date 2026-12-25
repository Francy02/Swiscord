#include <common/logger.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <swiscord/swiscord_game_video.hpp>

namespace {
constexpr size_t kReadSize = 0x54000;
constexpr size_t kPage = 0x1000;

uint64_t nowUs() { return armTicksToNs(armGetSystemTick()) / 1000; }

constexpr u64 kSysDvr = 0x00FF0000A53BB665;

Result readSlice(uint8_t *data, u32 *size, u64 *stamp) {
  // Begin is global and asserts if repeated: only when the recorder says that
  // nobody issued it, and never twice.
  static bool begun = false;
  constexpr Result kNotInitialized = 0x3e8d4;
  Result rc = grcdTransfer(GrcStream_Video, data, kReadSize, nullptr, size, stamp);
  if (rc == kNotInitialized && !begun) {
    begun = true;
    rc = grcdBegin();
    Logger::write("Game video: recorder started 0x%x\n", rc);
    if (R_SUCCEEDED(rc))
      rc = grcdTransfer(GrcStream_Video, data, kReadSize, nullptr, size, stamp);
  }
  return rc;
}
}  // namespace

RecorderLoan::System SwiscordGameVideo::rival() {
  RecorderLoan::System system;
  system.running = [] {
    if (R_FAILED(pmdmntInitialize())) return false;
    u64 pid = 0;
    const bool found = R_SUCCEEDED(pmdmntGetProcessId(&pid, kSysDvr)) && pid;
    pmdmntExit();
    return found;
  };
  system.stop = [] {
    Result rc = pmshellInitialize();
    if (R_SUCCEEDED(rc)) {
      rc = pmshellTerminateProgram(kSysDvr);
      pmshellExit();
    }
    Logger::write("SysDVR: off during the stream 0x%x\n", rc);
    return R_SUCCEEDED(rc);
  };
  system.start = [] {
    Result rc = pmshellInitialize();
    if (R_SUCCEEDED(rc)) {
      const NcmProgramLocation place{kSysDvr, NcmStorageId_None, {}};
      u64 pid = 0;
      rc = pmshellLaunchProgram(0, &place, &pid);
      pmshellExit();
    }
    return R_SUCCEEDED(rc);
  };
  system.wait = [] { svcSleepThread(20000000); };
  return system;
}

SwiscordGameVideo &SwiscordGameVideo::instance() {
  static SwiscordGameVideo video;
  return video;
}

SwiscordGameVideo::SwiscordGameVideo() {
  mutexInit(&_lock);
  condvarInit(&_wake);
  mutexInit(&_queue_lock);
  condvarInit(&_queue_wake);
  mutexInit(&_clock_lock);
}

bool SwiscordGameVideo::start(Sink sink) {
  if (!_thread_ok) {
    // Reading is short and urgent, after the sound of the game (0x29); sending
    // stays just below voice and IPC (0x2C).
    Result rc = threadCreate(&_thread, readerEntry, this, nullptr, 0x8000, 0x2A, -2);
    if (R_SUCCEEDED(rc)) {
      rc = threadCreate(&_sender, senderEntry, this, nullptr, 0x20000, 0x2D, -2);
      if (R_FAILED(rc)) threadClose(&_thread);
    }
    if (R_FAILED(rc)) {
      Logger::write("Game video: threadCreate 0x%x\n", rc);
      return false;
    }
    _thread_ok = true;
    threadStart(&_thread);
    threadStart(&_sender);
  }
  mutexLock(&_lock);
  _frames = _errors = _last_error = 0;
  _reads = _overflows = _max_queue = _max_send_ms = 0;
  _read_gap_ms = _sent_gap_ms = _delay_ms = 0;
  _active = true;
  _paused = false;
  _feed.start(std::move(sink), nowUs());
  updateClock();
  condvarWakeAll(&_wake);
  mutexUnlock(&_lock);
  Logger::write("Game video: started\n");
  return true;
}

void SwiscordGameVideo::stop() {
  mutexLock(&_lock);
  const bool active = _feed.active();
  _active = false;
  _feed.stop();
  updateClock();
  clearQueue();
  mutexUnlock(&_lock);
  if (active) logStats();
}

// Readers must not wait for _lock, held while a frame is sent.
Swiscord::GameMediaClock SwiscordGameVideo::clock() {
  mutexLock(&_clock_lock);
  const Swiscord::GameMediaClock clock = _clock;
  mutexUnlock(&_clock_lock);
  return clock;
}

void SwiscordGameVideo::updateClock() {
  mutexLock(&_clock_lock);
  _clock = _feed.clock();
  mutexUnlock(&_clock_lock);
}

void SwiscordGameVideo::clearQueue() {
  mutexLock(&_queue_lock);
  for (const Slice &slice : _queue) std::free(slice.memory);
  _queue.clear();
  _queued = 0;
  mutexUnlock(&_queue_lock);
}

void SwiscordGameVideo::tick() {
  // Never wait for the reader here: it may be sending a large frame.
  if (!mutexTryLock(&_lock)) return;
  mutexLock(&_queue_lock);
  const bool idle = _queue.empty();
  mutexUnlock(&_queue_lock);
  if (idle) _feed.onIdle(nowUs());
  updateClock();
  _paused = _feed.paused();
  mutexUnlock(&_lock);
}

void SwiscordGameVideo::logStats() {
  mutexLock(&_lock);
  const unsigned keys = _feed.keys(), stills = _feed.stills(), pauses = _feed.pauses();
  const unsigned gaps = _feed.gaps(), skipped = _feed.skipped();
  mutexUnlock(&_lock);
  Logger::write("Game video: read=%u frames=%u keys=%u gaps=%u skipped=%u overflow=%u "
                "stills=%u pauses=%u queue=%uK max_send=%ums read_gap=%ums sent_gap=%ums delay=%ums errors=%u rc=0x%x\n",
                _reads.load(), _frames.load(), keys, gaps, skipped, _overflows.load(),
                stills, pauses, _max_queue.load() / 1024, _max_send_ms.exchange(0),
                _read_gap_ms.exchange(0), _sent_gap_ms.exchange(0), _delay_ms.exchange(0),
                _errors.load(), _last_error.load());
}

void SwiscordGameVideo::readerEntry(void *self) {
  static_cast<SwiscordGameVideo *>(self)->reader();
}

void SwiscordGameVideo::senderEntry(void *self) {
  static_cast<SwiscordGameVideo *>(self)->sender();
}

void SwiscordGameVideo::reader() {
  uint8_t *memory = nullptr;
  bool open = false;
  uint64_t last = 0;
  for (;;) {
    if (!_active) {
      last = 0;
      // Leave the recorder and its memory to others while idle.
      if (open) grcdExit();
      open = false;
      std::free(memory);
      memory = nullptr;
      mutexLock(&_lock);
      while (!_active) condvarWait(&_wake, &_lock);
      mutexUnlock(&_lock);
    }

    Result rc = 0;
    if (!memory) memory = static_cast<uint8_t *>(aligned_alloc(kPage, kReadSize));
    if (memory && !open) {
      rc = grcdInitialize();
      open = R_SUCCEEDED(rc);
    }
    u32 size = 0;
    u64 stamp = 0;
    if (open && memory) rc = readSlice(memory, &size, &stamp);
    if (!open || !memory || R_FAILED(rc) || !size || size > kReadSize) {
      if (!_errors++) Logger::write("Game video: read failed 0x%x size=%u\n", rc, size);
      _last_error = rc;
      svcSleepThread(100000000);
      continue;
    }
    ++_reads;
    const uint64_t now = nowUs();
    if (last && (now - last) / 1000 > _read_gap_ms) _read_gap_ms = (now - last) / 1000;
    last = now;

    // Exceptions are disabled here: allocate without them and drop on failure.
    constexpr size_t kHead = Swiscord::GameVideoFeed::kHeadroom;
    Slice slice{static_cast<uint8_t *>(std::malloc(kHead + size)), size, stamp, now};
    bool stored = false;
    if (slice.memory) {
      std::memcpy(slice.memory + kHead, memory, size);
      mutexLock(&_queue_lock);
      if (_active && _queued + size <= kMaxQueued) {
        _queue.push_back(slice);
        _queued += size;
        if (_queued > _max_queue) _max_queue = _queued;
        stored = true;
        condvarWakeOne(&_queue_wake);
      }
      mutexUnlock(&_queue_lock);
      if (!stored) std::free(slice.memory);
    }
    if (!stored) ++_overflows;  // the feed waits for the next key frame
  }
}

void SwiscordGameVideo::sender() {
  uint64_t last = 0;
  for (;;) {
    mutexLock(&_queue_lock);
    while (_queue.empty()) condvarWait(&_queue_wake, &_queue_lock);
    mutexUnlock(&_queue_lock);

    // The feed is locked before taking the slice, so that stop() and start()
    // never leave an old slice for a new stream.
    mutexLock(&_lock);
    mutexLock(&_queue_lock);
    Slice slice{};
    const bool taken = !_queue.empty();
    if (taken) {
      slice = _queue.front();
      _queue.pop_front();
      _queued -= slice.size;
    }
    mutexUnlock(&_queue_lock);
    if (taken) {
      const uint32_t before = _feed.frames();
      const uint64_t start = nowUs();
      _feed.onSlice(slice.memory + Swiscord::GameVideoFeed::kHeadroom, slice.size,
                    slice.stamp, start);
      updateClock();
      std::free(slice.memory);
      const uint64_t end = nowUs();
      const uint32_t ms = static_cast<uint32_t>((end - start) / 1000);
      if (ms > _max_send_ms) _max_send_ms = ms;
      if (_feed.frames() != before) {
        const uint32_t delay = static_cast<uint32_t>((end - slice.read) / 1000);
        if (delay > _delay_ms) _delay_ms = delay;
        if (before && (end - last) / 1000 > _sent_gap_ms) _sent_gap_ms = (end - last) / 1000;
        last = end;
      }
      if (!before && _feed.frames()) {
        char hex[64 * 2 + 1] = {};
        const auto &sps = _feed.sps();
        for (size_t i = 0; i < sps.size() && i < 64; ++i)
          std::snprintf(hex + i * 2, 3, "%02X", sps[i]);
        Logger::write("Game video: first key frame %zu bytes, sps=%s\n", slice.size, hex);
      }
      if (_feed.active() && _feed.sps().empty() && !_errors++)
        Logger::write("Game video: unsupported stream header\n");
      _frames = _feed.frames();
      _paused = _feed.paused();
    }
    mutexUnlock(&_lock);
  }
}
