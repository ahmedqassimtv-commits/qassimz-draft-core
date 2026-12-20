#pragma once

#include "vfx/image.hpp"

namespace vfx {

enum class RadialBlurType {
    Spin,
    Zoom
};

class BlurSharpen {
public:
    static ImageRGBAF gaussianBlur(const ImageRGBAF& src, float sigmaX, float sigmaY);
    static ImageRGBAF fastBoxBlur(const ImageRGBAF& src, float radius, int iterations = 3);
    static ImageRGBAF directionalBlur(const ImageRGBAF& src, float angleDegrees, float lengthPx, int samples = 15);
    static ImageRGBAF radialBlur(const ImageRGBAF& src, float amount, float centerXNorm, float centerYNorm, RadialBlurType type = RadialBlurType::Zoom, int samples = 16);
    static ImageRGBAF sharpen(const ImageRGBAF& src, float amount);
    static ImageRGBAF unsharpMask(const ImageRGBAF& src, float amount, float radius, float threshold = 0.0f);
};

} // namespace vfx
