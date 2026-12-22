#pragma once
// Draft Core engine (EffectDraft Suite) - "Linear Overlay", a technical overlay drawn over a clip: boxes, markers,
// connections and labels that follow what the frame contains.
//
// Ported from shazeus/linear (MIT) - engine/third_party/linear/ATTRIBUTION.md names what was taken and what was
// replaced. The detection and drawing algorithms are upstream's; the host adapter, the label text and this contract
// are the engine's.
#include "qd/fx/Effect.h"

namespace qd::fx {

// The effect as the host creates it: describe(), preRender(), render().
[[nodiscard]] EffectPtr createLinearOverlay();

} // namespace qd::fx
