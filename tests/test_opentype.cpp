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
// Lam-alef is one glyph in every Arabic font, made by a required or a standard ligature; with both off it is two.
size_t glyphs(const std::string& text, std::vector<Feature> features) {
    TextStyle st;
    st.size = 48;
    st.text = text;
    st.features = std::move(features);
    const auto l = layout(st);
    return l ? l.value().glyphs.size() : 0;
}
std::vector<Feature> apart(size_t begin, size_t end) { return {{"rlig", 0, begin, end}, {"liga", 0, begin, end}}; }
} // namespace

OTEST(opentype_a_feature_changes_the_glyphs) {
    OCHECK(glyphs("لا", {}) > 0);
    OCHECK(glyphs("لا", apart(0, SIZE_MAX)) == glyphs("لا", {}) + 1);
}

OTEST(opentype_a_feature_can_reach_some_letters_only) {
    const size_t both = glyphs("لا لا", {});
    OCHECK(glyphs("لا لا", apart(0, 2)) == both + 1);
    OCHECK(glyphs("لا لا", apart(3, 5)) == both + 1);
    OCHECK(glyphs("لا لا", apart(0, 5)) == both + 2);
}

OTEST(opentype_positions_count_across_lines) {
    const size_t both = glyphs("لا\nلا", {});
    OCHECK(glyphs("لا\nلا", apart(3, 5)) == both + 1);        // the second line only
    OCHECK(glyphs("لا\nلا", apart(0, SIZE_MAX)) == both + 2);
}

OTEST(opentype_bad_features_are_skipped) {
    const size_t plain = glyphs("لا", {});
    OCHECK(glyphs("لا", {{"", 1}, {"lig", 0}, {"rligs", 0}}) == plain);
    OCHECK(glyphs("لا", apart(1, 1)) == plain);               // an empty range
    OCHECK(glyphs("لا", apart(40, 90)) == plain);             // past the end
}

OTEST(opentype_lists_what_the_font_has) {
    const auto tags = fontFeatures(resolveFont("Noto Sans Arabic"));
    OCHECK(std::is_sorted(tags.begin(), tags.end()));
    OCHECK(!tags.empty());  // which ones depends on the font the machine gives for the name
    OCHECK(std::all_of(tags.begin(), tags.end(), [](const std::string& t) { return t.size() == 4; }));
    OCHECK(std::adjacent_find(tags.begin(), tags.end()) == tags.end());
    OCHECK(fontFeatures("/no/such/font.ttf").empty());
}
