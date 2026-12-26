#pragma once
// Draft Core engine (EffectDraft Suite) - how the camera shook, and what takes it out again (Warp Stabilizer).
//
// Step 1, once for a clip: every frame of the media is compared with the one after it, and the step between them is kept:
// what the whole picture did, and what small parts of it did beside that. The steps are counted on the media's own frames,
// so a trim, a cut, a move or a change of speed leaves them right.
// Step 2, whenever a setting changes: the path the steps make is smoothed, and each frame gets the way from where it was to
// where the smooth path would have had it.
//
// Places are counted from the middle of the picture in picture widths, so the same steps serve every preview size.
#include "qd/core/Result.h"
#include "qd/core/Time.h"
#include "qd/image/Image.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace qd::stabilize {

using Matrix = std::array<double, 9>;  // row by row; takes a place to a place, the last row for perspective
inline constexpr Matrix kStill{1, 0, 0, 0, 1, 0, 0, 0, 1};
inline constexpr int kAcross = 6, kDown = 12;  // the parts of the picture that are followed on their own
using Parts = std::array<std::array<float, 2>, kAcross * kDown>;

struct Step {
    Matrix all = kStill;
    Parts parts{};      // what each part did beside that
    bool cut = false;   // these two frames are not one shot
};

struct Track {
    Rational rate{30, 1};    // the media's frames a second
    std::int64_t first = 0;  // the media frame the steps begin on; there is one frame more than there are steps
    float shape = 1;         // the picture's height over its width
    bool detailed = false;
    std::vector<Step> steps;

    std::size_t frames() const { return steps.size() + 1; }
    bool covers(std::int64_t from, std::int64_t to) const { return !steps.empty() && from >= first && to < first + std::int64_t(frames()); }
};

// What happened between a frame and the next. detailed: looked at closer.
[[nodiscard]] Step between(const Image& one, const Image& next, bool detailed);

[[nodiscard]] std::string text(const Track& t);
[[nodiscard]] Result<Track> read(const std::string& text);

enum class Method { Position, PositionScaleRotation, Perspective, Subspace };
enum class Framing { Only, Crop, CropAutoScale, SynthesizeEdges };

struct Settings {
    bool still = false;       // No Motion; else Smooth Motion
    float smoothness = 0.5f;  // 1: a second to each side
    Method method = Method::Subspace;
    bool preserveScale = false;
    bool ripple = false;      // Rolling Shutter Ripple: Enhanced
    Framing framing = Framing::CropAutoScale;
    float maxScale = 1.5f, extraScale = 1, margin = 0;
    bool operator==(const Settings&) const = default;
};

struct Fix {
    Matrix from = kStill;  // a place in the steady picture -> the place in the frame it is taken from
    Parts parts{};         // and what is taken off it there
    bool bent = false;     // parts has something in it
};

struct Solved {
    Rational rate{30, 1};
    std::int64_t first = 0;
    float shape = 1;
    float scale = 1;               // the picture is made this much larger, the same on every frame
    float needed = 1;              // what would have filled the frame, had it been allowed
    std::vector<Fix> frames;
    // The fix at a time of the media. between: the picture there is made of two frames. False: that was not analysed.
    bool at(Time media, bool between, Fix& out) const;
};
[[nodiscard]] Solved solve(const Track& t, const Settings& s);

[[nodiscard]] std::array<float, 2> partsAt(const Parts& p, float across, float down);  // 0..1 over the picture

}  // namespace qd::stabilize
