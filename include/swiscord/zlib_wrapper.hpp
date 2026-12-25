#pragma once

#include <zlib.h>

#include <fstream>
#include <string>

class ZlibWrapper {
 private:
  std::istream *_stream = nullptr;
  char _in_buf[1024]{};
  z_stream _infstream{};

 public:
  ZlibWrapper();

  ~ZlibWrapper();

  void set_stream(std::istream *stream);

  // The same from memory, which must stay there while reading.
  void set_memory(const std::string &data);

  int64_t read(char *buf, size_t size);
};
