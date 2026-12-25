#pragma once

#include <cstdint>

// Embedded by assets.s: the applet has no romfs of its own.
extern "C" {
extern const uint8_t inter_medium[], inter_medium_end[];
extern const uint8_t inter_bold[], inter_bold_end[];
}
