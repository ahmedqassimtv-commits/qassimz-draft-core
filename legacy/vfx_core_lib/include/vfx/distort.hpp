#pragma once

#include "vfx/image.hpp"

namespace vfx {

struct Transform2DParams {
    float anchorX = 0.5f;     // normalized [0..1]
    float anchorY = 0.5f;
    float positionX = 0.5f;   // normalized [0..1]
    float positionY = 0.5f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotationDeg = 0.0f;
    float opacity = 1.0f;
};

enum class WaveType {
    Sine,
    Triangle,
    Square
};

struct WaveWarpParams {
    WaveType type = WaveType::Sine;
    float waveHeightPx = 10.0f;
    float waveWidthPx = 40.0f;
    float directionDeg = 0.0f;
    float phaseRad = 0.0f;
};

class Distort {
public:
    static ImageRGBAF transform2D(const ImageRGBAF& src, const Transform2DParams& p);
    static ImageRGBAF mirror(const ImageRGBAF& src, float centerXNorm, float centerYNorm, float angleDeg);
    static ImageRGBAF bulge(const ImageRGBAF& src, float centerXNorm, float centerYNorm, float radiusPx, float height);
    static ImageRGBAF waveWarp(const ImageRGBAF& src, const WaveWarpParams& p);
    static ImageRGBAF opticsCompensation(const ImageRGBAF& src, float fovDistortion, bool reverseLens = false);
};

} // namespace vfx
