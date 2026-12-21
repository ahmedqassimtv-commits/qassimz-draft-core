#pragma once

#include "vfx/gpu/gpu_foundation.hpp"
#include <array>

namespace vfx {
namespace gpu {

enum class ToneMapMode {
    None,
    Reinhard,
    ITU2390_MaxRGB,
    ACES_Filmic
};

struct ColorWheelsToneMapParams {
    float liftR = 0.0f, liftG = 0.0f, liftB = 0.0f;
    float gammaR = 1.0f, gammaG = 1.0f, gammaB = 1.0f;
    float gainR = 1.0f, gainG = 1.0f, gainB = 1.0f;
    float saturation = 1.0f;
    ToneMapMode toneMap = ToneMapMode::ITU2390_MaxRGB;
    float peakLuminanceNits = 1000.0f;
    float targetNits = 100.0f;
};

enum class UltraKeyViewMode {
    Composite,
    AlphaChannel,
    ColorChannel
};

struct UltraKeyGpuParams {
    PixelF keyColor{0.0f, 1.0f, 0.0f, 1.0f};
    float transparency = 0.25f;
    float pedestal = 0.12f;
    float spillSuppression = 0.6f;
    float chokePx = 0.0f;
    UltraKeyViewMode viewMode = UltraKeyViewMode::Composite;
};

struct StabilizerWarpGpuParams {
    // 3x3 inverse homography (output pixel -> source pixel)
    std::array<float, 9> invHomography = {1, 0, 0, 0, 1, 0, 0, 0, 1};
};

struct VRRotateSphereParams {
    float yawDeg = 0.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
};

class GpuEffectsPipeline {
public:
    explicit GpuEffectsPipeline(GpuContext& ctx);

    void runColorWheelsToneMap(const GpuTexture2D& inTex, GpuTexture2D& outTex, const ColorWheelsToneMapParams& p);
    void runUltraKey(const GpuTexture2D& inTex, GpuTexture2D& outTex, const UltraKeyGpuParams& p);
    void runStabilizerWarp(const GpuTexture2D& inTex, GpuTexture2D& outTex, const StabilizerWarpGpuParams& p);
    void runVRRotateSphere(const GpuTexture2D& inTex, GpuTexture2D& outTex, const VRRotateSphereParams& p);

private:
    GpuContext& ctx_;
};

} // namespace gpu
} // namespace vfx
