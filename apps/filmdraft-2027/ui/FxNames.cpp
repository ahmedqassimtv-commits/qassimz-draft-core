// FilmDraft Pro 2027 - the board's name for a parameter and the engine's name for the same one.
//
// Effect Controls matches a board row to an engine parameter by its label, so a row the two sides word
// differently was drawn disabled although the engine had the parameter behind it. These pairs are generated
// by tools/draftui/gen_fx_names.py from the audit's own output - the labels the engine really gave each
// effect - and never typed. A row with no pair here stays disabled and says why, which is the truth.
#include "Editor.h"

namespace fd {
namespace {
struct FxName {
    const char* type;   // the engine's effect type
    const char* board;  // the row's label on the board
    const char* engine; // the label the engine gives that parameter
};
constexpr FxName kFxNames[] = {
    {"filter.transform", "Uniform Scale", "Scale"},
    {"fx.adjust.levels", "Black Input Level", "Input Black"},
    {"fx.adjust.levels", "Black Output Level", "Output Black"},
    {"fx.adjust.levels", "White Input Level", "Input White"},
    {"fx.adjust.levels", "White Output Level", "Output White"},
    {"fx.generate.four_color_gradient", "Colour 1", "Color 1"},
    {"fx.generate.four_color_gradient", "Colour 2", "Color 2"},
    {"fx.generate.four_color_gradient", "Colour 3", "Color 3"},
    {"fx.generate.four_color_gradient", "Colour 4", "Color 4"},
    {"fx.keying.chroma_key", "Key Colour", "Key Color"},
    {"fx.keying.chroma_key", "Spill", "Spill Suppression"},
    {"fx.noise.noise", "Use Colour Noise", "Use Color Noise"},
    {"fx.stylize.strobe_light", "Strobe", "Strobe Color"},
    {"fx.stylize.strobe_light", "Strobe Colour", "Strobe Color"},
    {"fx.stylize.strobe_light", "Strobe Operator", "Strobe Color"},
};
}  // namespace

// The engine's label for a board row of this effect, or nullptr when the two sides have no pair here.
const char* fxEngineName(const std::string& type, const std::string& board) {
    for (const auto& p : kFxNames)
        if (type == p.type && board == p.board) return p.engine;
    return nullptr;
}
}  // namespace fd
