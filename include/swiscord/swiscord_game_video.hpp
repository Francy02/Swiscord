#pragma once

#include <switch.h>

#include <atomic>
#include <deque>
#include <swiscord/game_video_feed.hpp>
#include <swiscord/processor_load.hpp>
#include <swiscord/recorder_loan.hpp>

// Hardware 720p30 H.264 of the running game, from the system recorder (grc:d).
// A read blocks for as long as the game is suspended or missing and cannot be
// cancelled, so the threads live as long as the process and only the sink is
// attached and detached. A second thread sends: the recorder drops what is not
// read in time, and a key frame takes longer to send than to record.
class SwiscordGameVideo {
 public:
  using Sink = Swiscord::GameVideoFeed::Sink;
  static constexpr int kWidth = 1280, kHeight = 720, kFramerate = 30;

  static SwiscordGameVideo &instance();
  // Turns SysDVR off and on: it wants the recorder for itself.
  static RecorderLoan::System rival();
  bool start(Sink sink);
  // On return the sink is not running and will not be called again.
  void stop();
  // Keeps the stream alive during pauses. Call from the main loop.
  void tick();

  bool hasVideo() const { return _frames > 0; }
  bool isPaused() const { return _paused; }
  // How much is waiting to be sent, bytes.
  size_t waiting() const { return _queued; }
  Swiscord::GameMediaClock clock();
  void logStats();
  u64 ticks() const { return ProcessorLoad::spent({&_thread, &_sender}); }

 private:
  SwiscordGameVideo();
  static void readerEntry(void *self);
  static void senderEntry(void *self);
  void reader();
  void sender();

  struct Slice {
    uint8_t *memory = nullptr;  // GameVideoFeed::kHeadroom free bytes, then the slice
    size_t size = 0;
    uint64_t stamp = 0;
    uint64_t read = 0;
  };
  void clearQueue();
  void updateClock();  // with _lock held
  static constexpr size_t kMaxQueued = 0xC0000;

  Thread _thread{}, _sender{};
  bool _thread_ok = false;
  Mutex _lock;
  CondVar _wake;
  Mutex _queue_lock;  // never held while sending; taken after _lock if both
  CondVar _queue_wake;
  Mutex _clock_lock;  // held only to copy _clock
  Swiscord::GameMediaClock _clock;
  std::deque<Slice> _queue;
  std::atomic<size_t> _queued{0};
  std::atomic<uint32_t> _reads{0}, _overflows{0}, _max_queue{0}, _max_send_ms{0};
  // Since the last logStats(): longest interval between reads and between sent
  // frames, longest time from read to sent.
  std::atomic<uint32_t> _read_gap_ms{0}, _sent_gap_ms{0}, _delay_ms{0};
  Swiscord::GameVideoFeed _feed;
  std::atomic<uint32_t> _frames{0}, _errors{0}, _last_error{0};
  std::atomic<bool> _paused{false}, _active{false};
};
