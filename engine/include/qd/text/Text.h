#pragma once
// Draft Core engine (EffectDraft Suite) - text engine.
// Proper Arabic (and any script): FriBidi for the Unicode bidirectional algorithm (RTL/LTR mixing,
// numbers inside Arabic), HarfBuzz for shaping (letter joining, ligatures like لا, marks/tashkeel,
// kerning), FreeType for outlines with sub-pixel positioning, fontconfig to find fonts by family.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "qd/core/Math.h"
#include "qd/text/Kerning.h"
#include "qd/core/Result.h"
#include "qd/image/Image.h"

namespace qd::text {

enum class Align { Start, Center, End, Left, Right };  // Start/End follow the paragraph direction
enum class Direction { Auto, LTR, RTL };

// One OpenType feature of the font, for the whole text or for some of its characters (salt, swsh, ss01, dlig, onum, ...).
struct Feature {
    std::string tag;       // four letters, as the font names it
    unsigned value = 1;    // 0 turns it off; for a feature with several alternates, which one (from 1)
    size_t begin = 0;      // code points of TextStyle::text, '\n' counted and '\r' not
    size_t end = SIZE_MAX; // not included
};

// Letters [from, to) that look different from the rest; what is not set is as the rest.
struct Span {
    size_t from = 0, to = 0;
    std::string family;
    int weight = 0;             // 0 = as the rest
    int italic = -1;            // -1 = as the rest
    float times = 1;            // their size over the size of the rest
    float raise = 0;            // pixels up from where the line runs, over the text's own
    std::optional<Color> fill;
    int underline = -1, strike = -1;  // -1 = as the rest
};

struct TextStyle {
    std::string text;                  // UTF-8; '\n' starts a new paragraph
    std::string family = "Noto Sans Arabic";
    int weight = 400;                  // 100..900 (700 = bold)
    bool italic = false;
    float size = 72;                   // pixels (em size)
    float lineSpacing = 1.25f;         // multiple of the font's line height
    float tracking = 0;                // extra pixels between clusters (not applied inside Arabic words)
    float tab = 0;                     // pixels between tab stops, from where the line begins; 0 = as wide as the font says
    float tsume = 0;                   // 0..1: how much of the empty room on either side of a letter is taken away (not inside Arabic words)
    std::vector<std::pair<size_t, float>> kern;  // {after which code point of `text`, by how much} in thousandths of the size
    std::vector<Span> spans;           // one after another, none over another
    float maxWidth = 0;                // > 0: wrap paragraphs at word boundaries
    Align align = Align::Center;
    Direction direction = Direction::Auto;
    Color fill = Color(1, 1, 1, 1);
    Color stroke = Color(0, 0, 0, 1);
    float strokeWidth = 0;             // pixels, drawn outside the fill
    Color shadow = Color(0, 0, 0, 0.6f);
    Vec2 shadowOffset = {0, 0};        // zero offset and zero blur = no shadow
    float shadowBlur = 0;
    std::vector<Feature> features;     // over the font's own defaults; a tag that is not four characters is skipped
    bool bolder = false;               // the outline thickened, for a font that has no bold of its own
    enum class Caps { AsTyped, All, Small } caps = Caps::AsTyped;
    enum class Script { Normal, Super, Sub } script = Script::Normal;
    bool underline = false, strike = false;
    float baseline = 0;                // pixels up from where the line runs
    bool vertical = false;             // letters under one another, columns from the right
    // The fill: one colour, or on its way from `fill` to `fill2` along a line (degrees, 0 = to the right) or from the middle.
    enum class Paint { Solid, Linear, Radial } paint = Paint::Solid;
    Color fill2 = Color(1, 1, 1, 1);
    float paintAngle = 90;
    enum class StrokeAt { Outer, Center, Inner } strokeAt = StrokeAt::Outer;
    Color stroke2 = Color(0, 0, 0, 1);
    float stroke2Width = 0;            // a second line round the first
    Color behind = Color(0, 0, 0, 0);  // a plate behind the words; no alpha = none
    float behindRoom = 0, behindRadius = 0;
    float reveal = 1;                  // typewriter: fraction of characters shown, in reading order
};

struct PlacedGlyph {
    unsigned glyph = 0;
    float x = 0, y = 0;    // pen position (baseline) relative to the text block's top-left
    unsigned cluster = 0;  // index of the first code point it came from, in the paragraph's logical order
    int paragraph = 0;
    int order = 0;         // reading-order index of its cluster across the whole text (for reveal)
    bool rtl = false;
    float scale = 1;       // smaller in small capitals
    int span = -1;         // index into TextStyle::spans, or none
    int font = 0;          // index into Layout::fonts (0 = the chosen font, others = automatic fallbacks)
};

// Where a letter stands, for a caret and a selection: the side one comes to first when reading and the other one, each from
// its top to its bottom (from its left to its right in vertical text).
struct Spot {
    Vec2 first[2], second[2];
};

struct Layout {
    std::vector<PlacedGlyph> glyphs;
    float width = 0, height = 0;  // block size
    int lines = 0;
    int clusters = 0;             // total characters (reading order), for reveal
    bool rtlBase = false;         // direction of the first paragraph
    struct Rule { float x, baseline, width; };
    std::vector<Rule> rules;      // where each line of words runs, for what is drawn under or through it
    std::vector<Spot> spots;      // one for each code point of the text ('\n' counted, '\r' not) and one for its end
    std::string fontPath;         // resolved font file
    std::vector<std::string> fonts;  // [0] = fontPath, then fallback fonts for characters it lacks (e.g. Latin in an Arabic font)
};

// Fonts --------------------------------------------------------------------------------------
std::string resolveFont(const std::string& family, int weight = 400, bool italic = false);
std::string fallbackFont(char32_t letter, int weight = 400, bool italic = false);  // a font that has it; empty: none does
std::vector<std::string> fontFamilies();  // installed families (for the Font menu)
std::vector<std::string> fontFeatures(const std::string& fontPath);  // OpenType tags in the font, sorted (for the type panel)

// Layout and rendering ------------------------------------------------------------------------
Result<Layout> layout(const TextStyle& style);

// Kerning (Kerning.h) after the text was changed: what lies past the change goes along with its letters.
std::string kernMoved(const std::string& kern, const std::string& before, const std::string& after);
// Words that look different (Spans.h), the same way: what is written at the end of one of them looks like it.
std::string looksMoved(const std::string& looks, const std::string& before, const std::string& after);
// The whole picture of a text block: its size in pixels, and how far inside it the layout begins (room for stroke and shadow).
struct Block {
    int width = 0, height = 0, pad = 0;
};
Result<Block> measure(const TextStyle& style);
// Pixels of that picture, as [x0, x1) by [y0, y1).
struct Part {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};
// Renders the text block (premultiplied linear RGBA). `origin` (optional) receives the position of the
// layout's top-left inside the returned image (it is padded for stroke and shadow). With `part`, only that part of the
// picture is right to the pixel; what comes back reaches a little further when a shadow needs it, and `origin` says where it lies.
Result<Image> render(const TextStyle& style, Vec2* origin = nullptr, const Part* part = nullptr);

} // namespace qd::text
