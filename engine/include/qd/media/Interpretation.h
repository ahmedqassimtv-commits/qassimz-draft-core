#pragma once
// Draft Core - Interpret Footage: a file read as something else than it says it is. Its frames at another rate (25 frames
// a second shown at 24: the clip is longer and its sound lower, as when film is run slower), its alpha left out or turned
// round. The file is not touched; the project keeps what was asked, and every reader of the project gives the file so.
#include <memory>
#include <string>

#include "qd/core/Time.h"
#include "qd/media/Media.h"

namespace qd {

struct Interpretation {
    Rational fps{0};           // 0: the file's own
    bool ignoreAlpha = false;  // the picture is whole wherever it is
    bool invertAlpha = false;
    bool plain() const { return fps == Rational(0) && !ignoreAlpha && !invertAlpha; }
    bool operator==(const Interpretation&) const = default;
    std::string tag() const;   // for cache keys: "" for a plain one
};

// `inner` as `how` says. Plain: `inner` itself.
std::unique_ptr<MediaReader> interpreted(std::unique_ptr<MediaReader> inner, const Interpretation& how);

} // namespace qd
