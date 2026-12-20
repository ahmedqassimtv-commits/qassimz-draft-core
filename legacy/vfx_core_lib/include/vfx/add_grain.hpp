#pragma once

#include "vfx/image.hpp"
#include <cstdint>
#include <string>

namespace vfx {

enum class GrainViewingMode {
    Preview,
    BlendingMatte,
    FinalOutput
};

enum class GrainBlendMode {
    Film,
    Multiply,
    Add,
    Screen,
    Overlay
};

enum class FilmStockPreset {
    Custom,
    KodakVision3_500T,
    KodakTriX_400,
    FujiEterna_250D,
    IlfordHP5_400
};

struct GrainPreviewRegion {
    float centerX = 0.5f;   // normalized [0..1]
    float centerY = 0.5f;
    int width = 200;
    int height = 200;
    bool showBox = true;
    PixelF boxColor{1.0f, 1.0f, 1.0f, 1.0f};
};

struct AddGrainParams {
    GrainViewingMode viewingMode = GrainViewingMode::FinalOutput;
    GrainPreviewRegion previewRegion;

    // Tweaking
    float intensity = 1.0f;         // overall grain amplitude [0..5]
    float size = 1.0f;              // base grain size [0.1..5]
    float softness = 0.0f;          // extra blur softness [0..4]
    float aspectRatio = 1.0f;       // horizontal/vertical grain stretch [0.25..4]

    // Per-channel multipliers
    float redSize = 1.0f;
    float greenSize = 1.0f;
    float blueSize = 1.0f;
    float redIntensity = 1.0f;
    float greenIntensity = 1.0f;
    float blueIntensity = 1.0f;

    // Color
    float saturation = 1.0f;        // [0..2]
    bool monochromatic = false;
    PixelF tintColor{1.0f, 0.96f, 0.90f, 1.0f};
    float tintAmount = 0.0f;        // [0..1]

    // Application & tonal response
    GrainBlendMode blendMode = GrainBlendMode::Film;
    float shadowsWeight = 0.6f;     // [0..2]
    float midtonesWeight = 1.0f;    // [0..2]
    float highlightsWeight = 0.4f;  // [0..2]
    float midpoint = 0.5f;          // [0.05..0.95]

    // Animation
    uint32_t randomSeed = 1337;
    float animationSpeed = 1.0f;
    bool animateSmoothly = false;

    // Mix
    float blendWithOriginal = 0.0f; // [0..1], 0 = full grain, 1 = original
};

class AddGrainEffect {
public:
    static AddGrainParams makePreset(FilmStockPreset preset);

    // Renders grain onto input image at the given frameTime (in frames)
    static ImageRGBAF render(
        const ImageRGBAF& input,
        const AddGrainParams& params,
        double frameTime = 0.0);
};

} // namespace vfx
