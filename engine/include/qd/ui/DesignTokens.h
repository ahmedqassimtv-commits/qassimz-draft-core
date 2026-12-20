#pragma once
// Draft Core engine (EffectDraft Space) - the FilmDraft Pro design tokens (ui/tokens/md_tokens.json), built into the
// engine. Every app's interface takes its colours, type sizes, heights, spacing and radii from here, so the
// whole suite looks the same and a theme switch is one call. The file is compiled in (it is part of the closed
// engine); apps never read it from disk.
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"

namespace qd::ui {

// Themes in the file ("dark", "light", "wireframe").
std::vector<std::string> tokenThemes();

// Every token of one theme as a flat object {name: value}: the theme's colours plus the shared metrics
// (typography, sizing, spacing, radii, borders, opacity), with "{other-token}" references resolved.
// Composite typography tokens become objects with their parts resolved. Unknown theme -> error.
Result<Json> resolvedTokens(const std::string& theme);

// The whole file as built in (for tools that need the raw sections).
const std::string& tokensSource();

} // namespace qd::ui
