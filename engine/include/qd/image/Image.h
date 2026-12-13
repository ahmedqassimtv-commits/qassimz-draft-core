#pragma once
// Draft Core engine (Qassimz Draft) - image buffer.
// Internal working format: 32-bit float RGBA, linear light, premultiplied alpha.
// This is the same convention used by professional compositors (Nuke, After Effects 32bpc):
// blending and blurring in linear premultiplied space avoids dark fringes and banding.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "qd/core/Math.h"
#include "qd/core/Result.h"

namespace qd {

class Image {
public:
    Image() = default;
    Image(int width, int height, Color fill = Color(0, 0, 0, 0));

    int width() const { return m_width; }
    int height() const { return m_height; }
    bool empty() const { return m_width <= 0 || m_height <= 0; }
    size_t pixelCount() const { return static_cast<size_t>(m_width) * static_cast<size_t>(m_height); }

    float* data() { return m_pixels.data(); }
    const float* data() const { return m_pixels.data(); }
    float* row(int y) { return m_pixels.data() + static_cast<size_t>(y) * m_width * 4; }
    const float* row(int y) const { return m_pixels.data() + static_cast<size_t>(y) * m_width * 4; }

    Color pixel(int x, int y) const;
    void setPixel(int x, int y, Color c);
    void fill(Color c);

    // Bilinear sample at continuous coords (pixel centers at +0.5). Outside -> transparent.
    Color sample(float x, float y) const;

    // Conversions to/from 8-bit sRGB, straight (non-premultiplied) alpha.
    static Image fromRGBA8(const uint8_t* src, int width, int height, int strideBytes);
    void toRGBA8(uint8_t* dst, int strideBytes) const;

    // Debug I/O: binary PPM/PAM (no external dependencies).
    Result<void> writePPM(const std::string& path) const;

private:
    int m_width = 0;
    int m_height = 0;
    std::vector<float> m_pixels;
};

using ImagePtr = std::shared_ptr<Image>;
using ConstImagePtr = std::shared_ptr<const Image>;

// Color space helpers.
float srgbToLinear(float v);
float linearToSrgb(float v);

} // namespace qd
