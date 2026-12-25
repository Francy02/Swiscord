#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <swiscord/swiscord_settings.hpp>
#include <utility>

namespace {
std::string trim(const std::string &text) {
  const char *blank = " \t\r\n";
  const size_t first = text.find_first_not_of(blank);
  if (first == std::string::npos) return "";
  return text.substr(first, text.find_last_not_of(blank) - first + 1);
}

void number(const std::string &text, float most, std::atomic<float> &out) {
  char *end = nullptr;
  const float value = std::strtof(text.c_str(), &end);
  if (end != text.c_str() && std::isfinite(value) && value >= 0 &&
      value <= most)
    out = value;
}
}  // namespace

SwiscordSettings::SwiscordSettings(std::string path) : _path(std::move(path)) {
  std::string text;
  // The second is there only if the console went off while it was written.
  for (const char *extra : {"", ".new"}) {
    if (!text.empty()) break;
    if (FILE *file = fopen((_path + extra).c_str(), "rb")) {
      char part[512];
      size_t size;
      while (text.size() < 64 * 1024 &&
             (size = fread(part, 1, sizeof(part), file)) > 0)
        text.append(part, size);
      fclose(file);
    }
  }
  read(text);
}

void SwiscordSettings::read(const std::string &text) {
  std::string section;
  for (size_t start = 0; start < text.size();) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string line = trim(text.substr(start, end - start));
    start = end + 1;
    if (line.compare(0, 3, "\xEF\xBB\xBF") == 0) line = trim(line.substr(3));
    if (line.empty() || line[0] == ';' || line[0] == '#') continue;
    if (line[0] == '[') {
      section = trim(line.substr(1, line.find(']') - 1));
      continue;
    }
    const size_t equal = line.find('=');
    if (equal == std::string::npos) continue;
    const std::string name = section + "." + trim(line.substr(0, equal));
    std::string value = trim(line.substr(equal + 1));
    const bool on = value != "0";
    if (name == ".token") {
      // It is pasted by hand: often with its quotes.
      while (!value.empty() && (value[0] == '"' || value[0] == '\''))
        value.erase(0, 1);
      while (!value.empty() && (value.back() == '"' || value.back() == '\''))
        value.pop_back();
      _token = trim(value);
    } else if (name == "voice.mic_multiplier") {
      number(value, 100, _microphone_gain);
    } else if (name == "voice.mic_threshold") {
      number(value, 1, _microphone_threshold);
    } else if (name == "voice.global_audio_volume") {
      number(value, 100, _output_volume);
    } else if (name == "alerts.screen") {
      _notices = on;
    } else if (name == "alerts.sounds") {
      _sounds = on;
    } else if (name == "chat.visible") {
      _chats = on;
    }
  }
}

// Never half a file: the token is in there.
bool SwiscordSettings::write() const {
  char values[256];
  std::snprintf(values, sizeof(values),
                "\n[voice]\nmic_multiplier=%.4f\nmic_threshold=%.6f\n"
                "global_audio_volume=%.4f\n\n[alerts]\nscreen=%d\nsounds=%d\n"
                "\n[chat]\nvisible=%d\n",
                _microphone_gain.load(), _microphone_threshold.load(),
                _output_volume.load(), _notices ? 1 : 0, _sounds ? 1 : 0,
                _chats ? 1 : 0);
  const std::string text = "token=" + _token + "\n" + values;
  const std::string fresh = _path + ".new";
  FILE *file = fopen(fresh.c_str(), "wb");
  if (!file) return false;
  const bool good = fwrite(text.data(), 1, text.size(), file) == text.size();
  if (fclose(file) != 0 || !good) {
    remove(fresh.c_str());
    return false;
  }
  remove(_path.c_str());  // the card does not rename over a file
  return rename(fresh.c_str(), _path.c_str()) == 0;
}

std::string SwiscordSettings::token() const {
  std::scoped_lock lock(_mutex);
  return _token;
}

void SwiscordSettings::setToken(const std::string &token) {
  std::scoped_lock lock(_mutex);
  if (_token == token) return;
  _token = token;
  write();
}

void SwiscordSettings::tick(int64_t now) {
  if (_changed.exchange(false)) _write_at = now + 2000;
  if (_write_at < 0 || now < _write_at) return;
  _write_at = -1;
  std::scoped_lock lock(_mutex);
  write();
}
