#pragma once
// Draft Core engine (EffectDraft Suite) - CPU reference implementation of the core image operations.
// Every operation here is multithreaded through the JobSystem. A GPU backend
// (Vulkan/Metal/D3D12) can later implement the same interface 1:1 as shaders.
#include <string>
#include <vector>

#include "qd/core/Math.h"
#include "qd/image/Image.h"

namespace qd {

enum class BlendMode {
    Normal, Add, Multiply, Screen, Overlay, Darken, Lighten, Difference, SoftLight, HardLight,
};

const char* blendModeName(BlendMode m);
BlendMode blendModeFromName(const std::string& name);

struct ColorAdjust {
    float exposure = 0.0f;   // stops
    float brightness = 0.0f; // additive, -1..1
    float contrast = 1.0f;   // around mid-grey 0.18 (linear)
    float saturation = 1.0f;
    float gamma = 1.0f;
    Color tint{1, 1, 1, 1};  // per-channel multiplier

    bool isIdentity() const {
        return exposure == 0 && brightness == 0 && contrast == 1 && saturation == 1 && gamma == 1 &&
               tint == Color(1, 1, 1, 1);
    }
};

namespace ops {

// Composite `src` onto `dst` with an affine transform (src pixel space -> dst pixel space).
void composite(Image& dst, const Image& src, const Mat3& transform, float opacity = 1.0f,
               BlendMode mode = BlendMode::Normal);

// Normalized gaussian kernel weights used by CPU and GPU blur (identical results).
[[nodiscard]] std::vector<float> gaussianWeights(float radius);

// Separable gaussian blur. radius in pixels (sigma = radius / 3 ... effectively radius ~ 3 sigma).
[[nodiscard]] Image gaussianBlur(const Image& src, float radius);

// In-place color correction (works on un-premultiplied color, keeps alpha).
void colorAdjust(Image& img, const ColorAdjust& adj);

// Linear mix of two equally sized images: result = a*(1-t) + b*t.
[[nodiscard]] Image mix(const Image& a, const Image& b, float t);

// Multiply all channels (including alpha) by opacity (premultiplied fade).
void fade(Image& img, float opacity);

// Resize to a new size with bilinear filtering (box prefilter when downscaling by >2x).
[[nodiscard]] Image resize(const Image& src, int newWidth, int newHeight);
// The same for a small picture of a large one: the average of what each pixel covers, on the calling thread alone, so
// that thumbnails being made in the background leave the other cores to playback. At less than half it is resize().
[[nodiscard]] Image thumbnail(const Image& src, int width, int height);

// Simple procedural generators (useful for tests, titles backgrounds, solids).
[[nodiscard]] Image solid(int w, int h, Color c);
[[nodiscard]] Image linearGradient(int w, int h, Color from, Color to, bool vertical = false);
[[nodiscard]] Image checkerboard(int w, int h, int cell, Color a, Color b);
// Filled anti-aliased circle / rectangle shapes (shape layers).
void drawCircle(Image& dst, Vec2 center, float radius, Color c);
void drawRect(Image& dst, Vec2 topLeft, Vec2 size, Color c);

// Mean absolute difference per channel (for tests / regression checking).
[[nodiscard]] float meanAbsDiff(const Image& a, const Image& b);

} // namespace ops
} // namespace qd
