#pragma once

#include <common/logger.hpp>
#include <exception>

// What comes from outside may be something never seen before: that thing is
// skipped and written down, everything else goes on. false = skipped.
template <typename Work>
bool careful(const char *what, const Work &work) {
  try {
    work();
    return true;
  } catch (const std::exception &error) {
    Logger::write("%s skipped: %s\n", what, error.what());
    return false;
  }
}
