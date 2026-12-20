#pragma once

#include "vfx/image.hpp"

namespace vfx {

struct ChromaKeyParams {
    PixelF keyColor{0.0f, 1.0f, 0.0f, 1.0f}; // Green screen default
    float tolerance = 0.25f;                 // [0..1]
    float softness = 0.12f;                  // [0..1]
    float spillSuppression = 0.5f;           // [0..1]
};

struct LumaKeyParams {
    float threshold = 0.2f;                  // [0..1]
    float tolerance = 0.08f;
    bool keyOutBrighter = false;
};

enum class MatteChannel {
    Alpha,
    Luminance,
    Red,
    Green,
    Blue
};

class Keying {
public:
    static ImageRGBAF chromaKey(const ImageRGBAF& src, const ChromaKeyParams& p);
    static ImageRGBAF lumaKey(const ImageRGBAF& src, const LumaKeyParams& p);
    static ImageRGBAF simpleChoker(const ImageRGBAF& src, float chokePx); // >0 shrinks matte, <0 expands matte
    static ImageRGBAF setMatte(const ImageRGBAF& src, const ImageRGBAF& matteLayer, MatteChannel channel = MatteChannel::Luminance, bool invert = false);
};

} // namespace vfx
