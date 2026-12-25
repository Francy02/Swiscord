#pragma once

#include <switch.h>

#include <atomic>
#include <swiscord/game_audio_feed.hpp>
#include <swiscord/processor_load.hpp>

struct OpusEncoder;

// Audio of the running game for Go Live, from the same recorder as the video
// (grc:d). Unlike the console's final mix it does not contain the voices of the
// call, which would come back to their speakers as an echo. As for the video, a
// read cannot be cancelled: the threads stay and only the sink is attached. One
// only reads: the recorder keeps very little, and sending can wait for the
// network. The other encodes and sends.
class SwiscordStreamAudio {
 public:
  using Sink = Swiscord::GameAudioFeed::Sink;

  static SwiscordStreamAudio &instance();
  // Requires a started SwiscordGameVideo, which owns the recorder and the clock.
  bool start(Sink sink);
  // On return the sink is not running and will not be called again.
  void stop();

  bool hasAudio() const { return _sent > 0; }
  void logStats();
  u64 ticks() const { return ProcessorLoad::spent({&_thread, &_sender}); }

 private:
  SwiscordStreamAudio();
  static void readerEntry(void *self);
  static void senderEntry(void *self);
  void reader();
  void sender();

  static constexpr size_t kBlock = 0x1000;  // 1024 stereo samples, the recorder's unit
  static constexpr uint32_t kBlocks = 40;   // 850 ms
  struct Block {
    uint32_t size;
    uint64_t stamp;
  };

  Thread _thread{}, _sender{};
  bool _thread_ok = false;
  Mutex _lock;  // the feed, held while sending
  CondVar _wake;
  Mutex _queue_lock;  // never held while sending; taken after _lock if both
  CondVar _queue_wake;
  uint8_t *_memory = nullptr;  // kBlocks blocks, only during a stream
  Block _blocks[kBlocks] = {};
  uint32_t _first = 0, _count = 0;
  Swiscord::GameAudioFeed _feed;
  OpusEncoder *_encoder = nullptr;
  std::atomic<bool> _active{false};
  std::atomic<uint32_t> _reads{0}, _sent{0}, _errors{0}, _last_error{0}, _max_ms{0};
  std::atomic<uint32_t> _lost{0}, _max_queue{0}, _read_gap_ms{0};
  std::atomic<uint32_t> _peak{0};
};
