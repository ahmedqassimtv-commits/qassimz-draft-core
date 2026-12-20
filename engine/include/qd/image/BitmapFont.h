#pragma once
// Draft Core engine (EffectDraft Space) - tiny built-in 5x7 bitmap font for engine-drawn
// overlays (timecode, debug HUD, timeline labels). The real UI uses the platform text
// stack (FreeType + HarfBuzz for Arabic shaping) - see docs/ARCHITECTURE.md.
#include <string_view>

#include "qd/image/Image.h"

namespace qd::font {

// Draws ASCII text (lowercase is rendered as uppercase). Returns the advance width.
int drawText(Image& dst, int x, int y, std::string_view text, int scale, Color straightColor);
int textWidth(std::string_view text, int scale);
constexpr int kGlyphHeight = 7;

} // namespace qd::font
