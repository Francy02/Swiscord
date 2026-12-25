#include <sys/stat.h>

#include <common/logger.hpp>
#include <common/utils.hpp>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>

namespace Logger {

extern std::string_view log_name;

thread_local bool quiet = false;
std::atomic<bool> later{false};

namespace {
constexpr size_t kRoom = 16 * 1024, kLine = 1024;

struct Lines {
  char text[kRoom];
  size_t size = 0;
};
Lines blocks[2];
Lines *waiting = &blocks[0], *writing = &blocks[1];
// Who writes a line only needs the first one, never held while the card works.
std::mutex lines_mutex, file_mutex;

void append(const char *text, size_t size) {
  static bool folder = false;
  if (!folder) folder = Utils::create_directories(LOG_PATH "/");
  const std::string path =
      std::string(LOG_PATH "/").append(log_name).append(".txt");
  FILE *file = fopen(path.c_str(), "a");
  if (!file) return;
  fwrite(text, 1, size, file);
  struct stat info {};
  const bool full = fstat(fileno(file), &info) == 0 &&
                    info.st_size + static_cast<long long>(size) >= 1024 * 1024;
  fclose(file);
  if (!full) return;
  const std::string old =
      std::string(LOG_PATH "/").append(log_name).append(".old.txt");
  std::remove(old.c_str());
  std::rename(path.c_str(), old.c_str());
}
}  // namespace

void flush() {
  std::scoped_lock file(file_mutex);
  {
    std::scoped_lock lock(lines_mutex);
    if (!waiting->size) return;
    std::swap(waiting, writing);
    waiting->size = 0;
  }
  append(writing->text, writing->size);
}

void write(const char *format, ...) {
  if (quiet) return;
  char line[kLine];
  const time_t now = time(nullptr);
  tm date{};
  localtime_r(&now, &date);
  size_t size = strftime(line, sizeof(line), "%Y-%m-%d %H:%M:%S: ", &date);
  std::va_list values;
  va_start(values, format);
  const int more = std::vsnprintf(line + size, sizeof(line) - size, format, values);
  va_end(values);
  if (more < 0) return;
  size += more;
  if (size >= sizeof(line)) {  // cut, still a line
    size = sizeof(line) - 1;
    line[size - 1] = '\n';
  }
  while (true) {
    {
      std::scoped_lock lock(lines_mutex);
      if (size <= kRoom - waiting->size) {
        std::memcpy(waiting->text + waiting->size, line, size);
        waiting->size += size;
        break;
      }
    }
    flush();
  }
  if (!later) flush();
}
}  // namespace Logger
