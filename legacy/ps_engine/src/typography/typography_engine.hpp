#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ps {

struct ShapedGlyph {
    char32_t codepoint = 0; // Unicode Presentation Form-B for Arabic or original codepoint
    float advanceX = 0.0f;
    bool isRtl = false;
};

struct TextLayoutOptions {
    float fontSizePx = 24.0f;
    float trackingPx = 0.0f;
    float leadingPx = 28.0f;
    bool baseRtl = false;
};

class TypographyEngine {
public:
    static std::u32string utf8ToUtf32(const std::string& utf8);
    static std::string utf32ToUtf8(const std::u32string& u32);

    static bool isArabicChar(char32_t cp);

    // Full Arabic contextual shaping (Isolated/Initial/Medial/Final) + Lam-Alef ligatures + BiDi run ordering
    static std::vector<ShapedGlyph> shapeAndLayout(const std::string& utf8Text, const TextLayoutOptions& opts = TextLayoutOptions{});
};

} // namespace ps
