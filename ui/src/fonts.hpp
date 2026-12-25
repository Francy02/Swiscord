#pragma once

#include <switch.h>

#include "assets.hpp"
#include "canvas_soft.hpp"

namespace Discord {

// Ours first, then the ones of the console for the letters we do not have.
// Needs plInitialize().
inline void add_fonts(CanvasSoft &canvas) {
  canvas.addFont(Font::Regular, inter_medium);
  canvas.addFont(Font::Bold, inter_bold);
  for (const auto type :
       {PlSharedFontType_Standard, PlSharedFontType_ChineseSimplified,
        PlSharedFontType_ExtChineseSimplified,
        PlSharedFontType_ChineseTraditional, PlSharedFontType_KO,
        PlSharedFontType_NintendoExt}) {
    PlFontData data;
    if (R_SUCCEEDED(plGetSharedFontByType(&data, type)))
      canvas.addFallbackFont(data.address);
  }
}

}  // namespace Discord
