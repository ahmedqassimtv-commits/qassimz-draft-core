#pragma once

#include "vfx/image.hpp"

namespace vfx {

enum class StereoViewMode {
    StereoPairSideBySide,
    OverUnder,
    InterlaceUpperLLowerR,
    Difference,
    RedGreenLR,
    RedBlueLR,
    BalancedRedGreenLR,
    BalancedRedBlueLR,
    BalancedColoredRedBlue
};

enum class StereoUnits {
    Pixels,
    PercentOfSource
};

struct Stereo3DParams {
    StereoViewMode viewMode = StereoViewMode::BalancedColoredRedBlue;
    float sceneConvergence = 0.0f;    // horizontal offset
    float verticalAlignment = 0.0f;   // vertical offset
    StereoUnits units = StereoUnits::Pixels;
    bool swapLeftRight = false;
    float balance = 0.0f;             // [0..100] % ghosting/luminance balance
};

class Stereo3DGlassesEffect {
public:
    static ImageRGBAF render(
        const ImageRGBAF& leftView,
        const ImageRGBAF& rightView,
        const Stereo3DParams& params);
};

} // namespace vfx
