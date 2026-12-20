#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace vfx {

struct PixelF {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;

    PixelF() = default;
    PixelF(float r_, float g_, float b_, float a_ = 1.0f) : r(r_), g(g_), b(b_), a(a_) {}
};

inline float clamp01(float v) {
    return std::max(0.0f, std::min(1.0f, v));
}

inline float luminance(const PixelF& p) {
    return 0.2126f * p.r + 0.7152f * p.g + 0.0722f * p.b;
}

class ImageRGBAF {
public:
    ImageRGBAF() = default;
    ImageRGBAF(int w, int h, PixelF fill = PixelF{0.0f, 0.0f, 0.0f, 1.0f})
        : width_(w), height_(h), pixels_(static_cast<size_t>(w) * static_cast<size_t>(h), fill) {}

    int width() const { return width_; }
    int height() const { return height_; }
    bool empty() const { return width_ <= 0 || height_ <= 0 || pixels_.empty(); }

    PixelF& at(int x, int y) {
        return pixels_[static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)];
    }

    const PixelF& at(int x, int y) const {
        return pixels_[static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)];
    }

    PixelF atClamped(int x, int y) const {
        int cx = std::max(0, std::min(width_ - 1, x));
        int cy = std::max(0, std::min(height_ - 1, y));
        return at(cx, cy);
    }

    PixelF sampleBilinear(float x, float y, bool transparentOutside = false) const {
        if (empty()) return PixelF{0, 0, 0, 0};
        if (transparentOutside && (x < 0.0f || y < 0.0f || x > static_cast<float>(width_ - 1) || y > static_cast<float>(height_ - 1))) {
            return PixelF{0, 0, 0, 0};
        }
        float fx = std::floor(x);
        float fy = std::floor(y);
        int x0 = static_cast<int>(fx);
        int y0 = static_cast<int>(fy);
        float tx = x - fx;
        float ty = y - fy;

        PixelF p00 = atClamped(x0, y0);
        PixelF p10 = atClamped(x0 + 1, y0);
        PixelF p01 = atClamped(x0, y0 + 1);
        PixelF p11 = atClamped(x0 + 1, y0 + 1);

        auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
        PixelF top{lerp(p00.r, p10.r, tx), lerp(p00.g, p10.g, tx), lerp(p00.b, p10.b, tx), lerp(p00.a, p10.a, tx)};
        PixelF bot{lerp(p01.r, p11.r, tx), lerp(p01.g, p11.g, tx), lerp(p01.b, p11.b, tx), lerp(p01.a, p11.a, tx)};
        return PixelF{lerp(top.r, bot.r, ty), lerp(top.g, bot.g, ty), lerp(top.b, bot.b, ty), lerp(top.a, bot.a, ty)};
    }

    std::vector<float> toGrayscale() const {
        std::vector<float> gray(static_cast<size_t>(width_) * static_cast<size_t>(height_));
        for (size_t i = 0; i < pixels_.size(); ++i) {
            gray[i] = luminance(pixels_[i]);
        }
        return gray;
    }

    // Separable O(1)-per-pixel multi-pass box blur (approximates Gaussian blur)
    static ImageRGBAF fastBoxBlur(const ImageRGBAF& src, float radiusX, float radiusY, int iterations = 1) {
        if (src.empty() || (radiusX <= 0.01f && radiusY <= 0.01f) || iterations <= 0) {
            return src;
        }
        int rx = std::max(0, static_cast<int>(std::round(radiusX)));
        int ry = std::max(0, static_cast<int>(std::round(radiusY)));
        if (rx == 0 && ry == 0) return src;

        ImageRGBAF cur = src;
        ImageRGBAF tmp(src.width(), src.height());

        for (int it = 0; it < iterations; ++it) {
            // Horizontal pass
            if (rx > 0) {
                float inv = 1.0f / static_cast<float>(2 * rx + 1);
                for (int y = 0; y < cur.height(); ++y) {
                    float sr = 0, sg = 0, sb = 0, sa = 0;
                    for (int k = -rx; k <= rx; ++k) {
                        PixelF p = cur.atClamped(k, y);
                        sr += p.r; sg += p.g; sb += p.b; sa += p.a;
                    }
                    for (int x = 0; x < cur.width(); ++x) {
                        tmp.at(x, y) = PixelF{sr * inv, sg * inv, sb * inv, sa * inv};
                        PixelF pOut = cur.atClamped(x - rx, y);
                        PixelF pIn  = cur.atClamped(x + rx + 1, y);
                        sr += pIn.r - pOut.r;
                        sg += pIn.g - pOut.g;
                        sb += pIn.b - pOut.b;
                        sa += pIn.a - pOut.a;
                    }
                }
            } else {
                tmp = cur;
            }

            // Vertical pass
            if (ry > 0) {
                float inv = 1.0f / static_cast<float>(2 * ry + 1);
                for (int x = 0; x < cur.width(); ++x) {
                    float sr = 0, sg = 0, sb = 0, sa = 0;
                    for (int k = -ry; k <= ry; ++k) {
                        PixelF p = tmp.atClamped(x, k);
                        sr += p.r; sg += p.g; sb += p.b; sa += p.a;
                    }
                    for (int y = 0; y < cur.height(); ++y) {
                        cur.at(x, y) = PixelF{sr * inv, sg * inv, sb * inv, sa * inv};
                        PixelF pOut = tmp.atClamped(x, y - ry);
                        PixelF pIn  = tmp.atClamped(x, y + ry + 1);
                        sr += pIn.r - pOut.r;
                        sg += pIn.g - pOut.g;
                        sb += pIn.b - pOut.b;
                        sa += pIn.a - pOut.a;
                    }
                }
            } else {
                cur = tmp;
            }
        }
        return cur;
    }

    bool savePPM(const std::string& path) const {
        std::ofstream ofs(path, std::ios::binary);
        if (!ofs) return false;
        ofs << "P6\n" << width_ << " " << height_ << "\n255\n";
        for (const auto& p : pixels_) {
            uint8_t rgb[3] = {
                static_cast<uint8_t>(std::round(clamp01(p.r) * 255.0f)),
                static_cast<uint8_t>(std::round(clamp01(p.g) * 255.0f)),
                static_cast<uint8_t>(std::round(clamp01(p.b) * 255.0f)),
            };
            ofs.write(reinterpret_cast<const char*>(rgb), 3);
        }
        return true;
    }

    const std::vector<PixelF>& data() const { return pixels_; }
    std::vector<PixelF>& data() { return pixels_; }

private:
    int width_ = 0;
    int height_ = 0;
    std::vector<PixelF> pixels_;
};

} // namespace vfx
