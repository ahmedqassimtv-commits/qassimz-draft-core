#pragma once
// Draft Core engine - a photo document's text: what every letter looks like, how paragraphs are set, and the outlines
// they come to. The web page draws text by itself; everything here that needs fonts is in Type.cpp, on the desktop only.
#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "qd/core/Result.h"
#include "qd/photo/Geometry.h"

namespace qd::photo {

// How letters look. A text has one, and spans of it that differ have their own.
struct TextLook {
    std::string family = "Vazirmatn";
    int weight = 400;
    bool italic = false;
    float size = 72;      // pixels
    float leading = 1.2f; // of the size, from one baseline to the next...
    float pitch = 0;      // ...unless this says how many pixels
    float tracking = 0;   // thousandths of the size
    float kern = 0;       // the same, after this letter alone
    enum class Kerning : uint8_t { Metrics, Optical, None, Count };
    Kerning kerning = Kerning::Metrics;
    float wide = 1, high = 1;  // scale across and up
    float raise = 0;           // pixels above the baseline
    Colour colour{0, 0, 0, 255};
    bool bolder = false, slanted = false, underline = false, struck = false;  // made here, not the font's own
    enum class Caps : uint8_t { Asis, Small, All, Count };
    Caps caps = Caps::Asis;
    enum class Script : uint8_t { Normal, Super, Sub, Count };
    Script script = Script::Normal;
    enum class Digits : uint8_t { Asis, Western, Arabic, Persian, Count };
    Digits digits = Digits::Asis;
    std::string features;      // OpenType, over what the font does by itself: "dlig ss01 -liga salt=2"
    std::string language;      // "ar", "en", ...; "": the font's own
    unsigned glyph = 0;        // above 0: this one of the font's, whatever the letter would have been
    friend bool operator==(const TextLook&, const TextLook&) = default;
};
struct TextSpan {
    size_t begin = 0, end = 0;  // letters, counted as code points
    TextLook look;
    friend bool operator==(const TextSpan&, const TextSpan&) = default;
};

struct TextPara {
    std::string align = "start";  // start | center | end | left | right
    enum class Fill : uint8_t { No, Start, Center, End, All, Count };
    Fill fill = Fill::No;         // both edges straight, and what the last line does
    float left = 0, right = 0, first = 0, before = 0, after = 0;  // pixels
    enum class Way : uint8_t { Auto, LeftToRight, RightToLeft, Count };
    Way way = Way::Auto;
    float kashida = 0;            // 0..1: how much of a justified line's room Arabic letters take by stretching
    bool hyphens = false;
    friend bool operator==(const TextPara&, const TextPara&) = default;
};

// Fifteen ways to bend a block of text, as painters know them.
struct TextWarp {
    std::string style = "none";
    float bend = 0.5f, across = 0, down = 0;  // -1..1
    bool upright = false;                     // bent top to bottom instead
    friend bool operator==(const TextWarp&, const TextWarp&) = default;
};
constexpr std::array<std::string_view, 16> kWarps{"none", "arc", "arcLower", "arcUpper", "arch", "bulge", "shellLower", "shellUpper", "flag", "wave", "fish", "rise", "fisheye", "inflate", "squeeze", "twist"};
Point bent(const TextWarp& warp, Point p, float x, float y, float w, float h);  // p of the box x, y, w, h

struct TextSpec : TextLook {
    std::string text;                   // "\n" ends a paragraph, U+2028 only its line
    float boxWidth = 0, boxHeight = 0;  // above 0: lines break inside it
    std::string align = "start";        // what TextPara says, for a text with one kind of paragraph
    TextPara para;
    std::vector<TextPara> paras;        // one a paragraph where they differ; short of them, the last goes on
    std::vector<TextSpan> spans;        // in order, never over one another
    TextWarp warp;
    bool vertical = false;
    bool sharp = false;                 // no soft edges
    friend bool operator==(const TextSpec&, const TextSpec&) = default;
};
const TextLook& lookAt(const TextSpec& spec, size_t letter);
size_t lettersOf(std::string_view utf8);
// Replaces letters [from, to) with `utf8`; the spans move along, and what is typed looks like the letter before it.
void typeOver(TextSpec& spec, size_t from, size_t to, std::string_view utf8);
// Gives letters [from, to) a look: `change` is called with a copy of each span's own.
void dress(TextSpec& spec, size_t from, size_t to, const std::function<void(TextLook&)>& change);

// ---- on the desktop
struct TextLine {
    size_t begin = 0, end = 0;  // letters
    float top = 0, bottom = 0, baseline = 0, left = 0, right = 0;
    bool rtl = false;
    std::vector<std::array<float, 2>> cells;  // from where to where each letter goes along the line
    std::vector<float> places;  // where the caret stands before each letter, and after the last: end - begin + 1
};
struct TextShape {              // what one colour fills
    Colour colour{0, 0, 0, 255};
    std::vector<Contour> contours;
};
struct TextSet {
    std::vector<TextShape> shapes;
    std::vector<TextLine> lines;
    float left = 0, top = 0, right = 0, bottom = 0;  // the block, as set; letters may reach out of it
    float bendTop = 0, bendBottom = 0;               // from where to where a warp bends it
    bool more = false;                               // not all of it fitted into the box
};
// The text at (0, 0), its first baseline an ascent below. `scale` makes it larger without setting it anew.
Result<TextSet> setText(const TextSpec& spec, float scale = 1, bool outlines = true);
Result<Raster> textRaster(const TextSpec& spec, float scale);
struct FontStyle { std::string name; int weight = 400; bool italic = false; };
std::vector<FontStyle> stylesOf(const std::string& family);  // the ones that are installed, the lightest first
// The name a font's own file gives it, "OpenSans-BoldItalic", and the look such a name means. False: it is not installed,
// and the look has the family as the name spells it.
std::string postscriptName(const std::string& family, int weight, bool italic);
bool fontNamed(const std::string& postscript, TextLook& look);
struct GlyphInfo { unsigned glyph = 0; char32_t letter = 0; std::string name; };
// The other shapes the font has for a letter of the text, each with the feature that brings it.
struct Alternate { std::string feature; unsigned glyph = 0; };
std::vector<Alternate> alternatesOf(const TextSpec& spec, size_t letter);
std::vector<GlyphInfo> glyphsOf(const std::string& family, int weight, bool italic);  // all the font has, those of a letter first
// One of them drawn into w x h, how much of each pixel it covers.
std::vector<uint8_t> glyphPicture(const std::string& family, int weight, bool italic, unsigned glyph, int w, int h);

} // namespace qd::photo
