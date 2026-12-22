// OpenType features (text/Text.h): the shapes a font keeps for swashes, alternates, figures and ligatures.
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "qd/text/Text.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define OTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define OCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd::text;

namespace {
// The glyphs of one word of the text, by its first and last letter. "ب" written alone, first and last in a word are
// three glyphs in every Arabic font, chosen by the features init and fina; with both off a word is written unjoined.
// (Lam-alef would be the shorter proof, but fonts differ in which feature makes it: Segoe UI's survives rlig and liga.)
std::vector<unsigned> word(const std::string& text, std::vector<Feature> features, int paragraph, unsigned first, unsigned last) {
    TextStyle st;
    st.size = 48;
    st.text = text;
    st.features = std::move(features);
    std::vector<unsigned> out;
    if (const auto l = layout(st); l)
        for (const PlacedGlyph& g : l.value().glyphs)
            if (g.paragraph == paragraph && g.cluster >= first && g.cluster <= last) out.push_back(g.glyph);
    std::sort(out.begin(), out.end());
    return out;
}
std::vector<Feature> apart(size_t begin, size_t end) { return {{"init", 0, begin, end}, {"fina", 0, begin, end}}; }
} // namespace

OTEST(opentype_a_feature_changes_the_glyphs) {
    OCHECK(!word("بب", {}, 0, 0, 1).empty());
    OCHECK(word("بب", apart(0, SIZE_MAX), 0, 0, 1) != word("بب", {}, 0, 0, 1));
}

OTEST(opentype_a_feature_can_reach_some_letters_only) {
    const std::string text = "بب بب";
    const auto one = word(text, {}, 0, 0, 1), two = word(text, {}, 0, 3, 4);
    OCHECK(word(text, apart(0, 2), 0, 0, 1) != one && word(text, apart(0, 2), 0, 3, 4) == two);
    OCHECK(word(text, apart(3, 5), 0, 0, 1) == one && word(text, apart(3, 5), 0, 3, 4) != two);
    OCHECK(word(text, apart(0, 5), 0, 0, 1) != one && word(text, apart(0, 5), 0, 3, 4) != two);
}

OTEST(opentype_positions_count_across_lines) {
    const std::string text = "بب\nبب";
    const auto one = word(text, {}, 0, 0, 1), two = word(text, {}, 1, 0, 1);
    OCHECK(!two.empty());
    OCHECK(word(text, apart(3, 5), 0, 0, 1) == one && word(text, apart(3, 5), 1, 0, 1) != two);  // the second line only
    OCHECK(word(text, apart(0, SIZE_MAX), 0, 0, 1) != one && word(text, apart(0, SIZE_MAX), 1, 0, 1) != two);
}

OTEST(opentype_bad_features_are_skipped) {
    const auto plain = word("بب", {}, 0, 0, 1);
    OCHECK(word("بب", {{"", 1}, {"fin", 0}, {"finas", 0}}, 0, 0, 1) == plain);
    OCHECK(word("بب", apart(1, 1), 0, 0, 1) == plain);    // an empty range
    OCHECK(word("بب", apart(40, 90), 0, 0, 1) == plain);  // past the end
}

OTEST(opentype_lists_what_the_font_has) {
    const auto tags = fontFeatures(resolveFont("Noto Sans Arabic"));
    OCHECK(std::is_sorted(tags.begin(), tags.end()));
    OCHECK(!tags.empty());  // which ones depends on the font the machine gives for the name
    OCHECK(std::all_of(tags.begin(), tags.end(), [](const std::string& t) { return t.size() == 4; }));
    OCHECK(std::adjacent_find(tags.begin(), tags.end()) == tags.end());
    OCHECK(fontFeatures("/no/such/font.ttf").empty());
}
