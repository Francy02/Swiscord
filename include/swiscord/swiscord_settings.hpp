#pragma once

#include <atomic>
#include <mutex>
#include <string>

#define CONFIG_PATH "/config/swiscord"
#define CONFIG_NAME "swiscord.ini"

// The choices of the user, kept in a small text file. The values are read many
// times per second by the audio threads: they are always ready in memory.
class SwiscordSettings {
 public:
  explicit SwiscordSettings(std::string path = CONFIG_PATH "/" CONFIG_NAME);

  // Secret.
  std::string token() const;
  void setToken(const std::string &token);  // written at once

  float microphoneGain() const { return _microphone_gain; }
  float microphoneThreshold() const { return _microphone_threshold; }
  float outputVolume() const { return _output_volume; }
  bool notices() const { return _notices; }
  bool sounds() const { return _sounds; }
  bool chats() const { return _chats; }

  void setMicrophoneGain(float value) { change(_microphone_gain, value); }
  void setMicrophoneThreshold(float value) {
    change(_microphone_threshold, value);
  }
  void setOutputVolume(float value) { change(_output_volume, value); }
  void setNotices(bool value) { change(_notices, value); }
  void setSounds(bool value) { change(_sounds, value); }
  void setChats(bool value) { change(_chats, value); }

  // Call it now and then: a slider changes a value many times, the file is
  // written once, when it stays still for two seconds.
  void tick(int64_t now);

 private:
  const std::string _path;
  mutable std::mutex _mutex;  // _token and the file
  std::string _token;
  std::atomic<float> _microphone_gain{1}, _microphone_threshold{0},
      _output_volume{1};
  std::atomic<bool> _notices{true}, _sounds{true}, _chats{true};
  std::atomic<bool> _changed{false};
  int64_t _write_at = -1;

  template <typename T>
  void change(std::atomic<T> &value, T wanted) {
    if (value.exchange(wanted) != wanted) _changed = true;
  }
  void read(const std::string &text);
  bool write() const;
};
