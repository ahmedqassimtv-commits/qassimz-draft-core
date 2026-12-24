#include "qd/image/ImageOps.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd {

namespace {

struct NameEntry { BlendMode mode; const char* name; };
constexpr NameEntry kBlendNames[] = {
    {BlendMode::Normal, "normal"},     {BlendMode::Add, "add"},           {BlendMode::Multiply, "multiply"},
    {BlendMode::Screen, "screen"},     {BlendMode::Overlay, "overlay"},   {BlendMode::Darken, "darken"},
    {BlendMode::Lighten, "lighten"},   {BlendMode::Difference, "difference"},
    {BlendMode::SoftLight, "softlight"}, {BlendMode::HardLight, "hardlight"},
};

inline float hardLight(float cb, float cs) {
    return cs <= 0.5f ? cb * 2.0f * cs : 1.0f - (1.0f - cb) * (1.0f - (2.0f * cs - 1.0f));
}

inline float softLight(float cb, float cs) {
    if (cs <= 0.5f) return cb - (1.0f - 2.0f * cs) * cb * (1.0f - cb);
    float d = cb <= 0.25f ? ((16.0f * cb - 12.0f) * cb + 4.0f) * cb : std::sqrt(std::max(cb, 0.0f));
    return cb + (2.0f * cs - 1.0f) * (d - cb);
}

// Separable blend function B(Cb, Cs) on un-premultiplied values (W3C compositing spec).
inline float blendChannel(BlendMode m, float cb, float cs) {
    switch (m) {
        case BlendMode::Multiply: return cb * cs;
        case BlendMode::Screen: return cb + cs - cb * cs;
        case BlendMode::Overlay: return hardLight(cs, cb);
        case BlendMode::Darken: return std::min(cb, cs);
        case BlendMode::Lighten: return std::max(cb, cs);
        case BlendMode::Difference: return std::fabs(cb - cs);
        case BlendMode::SoftLight: return softLight(cb, cs);
        case BlendMode::HardLight: return hardLight(cb, cs);
        default: return cs;
    }
}

inline void blendPixel(float* d, const Color& s, BlendMode mode) {
    const float sa = s.a, da = d[3];
    if (mode == BlendMode::Normal) {
        const float k = 1.0f - sa;
        d[0] = s.r + d[0] * k; d[1] = s.g + d[1] * k; d[2] = s.b + d[2] * k; d[3] = sa + da * k;
        return;
    }
    if (mode == BlendMode::Add) {
        d[0] += s.r; d[1] += s.g; d[2] += s.b; d[3] = sa + da * (1.0f - sa);
        return;
    }
    const float invSa = sa > 1e-6f ? 1.0f / sa : 0.0f;
    const float invDa = da > 1e-6f ? 1.0f / da : 0.0f;
    const float sc[3] = {s.r, s.g, s.b};
    for (int c = 0; c < 3; ++c) {
        float Cs = sc[c] * invSa, Cb = d[c] * invDa;
        float B = blendChannel(mode, Cb, Cs);
        d[c] = sc[c] * (1.0f - da) + d[c] * (1.0f - sa) + sa * da * B;
    }
    d[3] = sa + da - sa * da;
}

std::vector<float> gaussianKernelImpl(float radius) {
    float sigma = std::max(radius / 3.0f, 0.01f);
    int half = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> k(static_cast<size_t>(half) * 2 + 1);
    float sum = 0;
    for (int i = -half; i <= half; ++i) {
        float v = std::exp(-(i * i) / (2.0f * sigma * sigma));
        k[static_cast<size_t>(i + half)] = v;
        sum += v;
    }
    for (auto& v : k) v /= sum;
    return k;
}

} // namespace

const char* blendModeName(BlendMode m) {
    for (auto& e : kBlendNames) if (e.mode == m) return e.name;
    return "normal";
}

BlendMode blendModeFromName(const std::string& name) {
    for (auto& e : kBlendNames) if (name == e.name) return e.mode;
    return BlendMode::Normal;
}

namespace ops {

void composite(Image& dst, const Image& src, const Mat3& transform, float opacity, BlendMode mode) {
    if (src.empty() || dst.empty() || opacity <= 0.0f) return;
    Mat3 inv;
    if (!transform.inverse(inv)) return;

    // Bounding box of the transformed source in destination space.
    const float sw = static_cast<float>(src.width()), sh = static_cast<float>(src.height());
    Vec2 corners[4] = {transform.apply({0, 0}), transform.apply({sw, 0}), transform.apply({0, sh}),
                       transform.apply({sw, sh})};
    float minX = corners[0].x, maxX = corners[0].x, minY = corners[0].y, maxY = corners[0].y;
    for (auto& c : corners) {
        minX = std::min(minX, c.x); maxX = std::max(maxX, c.x);
        minY = std::min(minY, c.y); maxY = std::max(maxY, c.y);
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(minX)) - 1);
    const int x1 = std::min(dst.width(), static_cast<int>(std::ceil(maxX)) + 1);
    const int y0 = std::max(0, static_cast<int>(std::floor(minY)) - 1);
    const int y1 = std::min(dst.height(), static_cast<int>(std::ceil(maxY)) + 1);
    if (x0 >= x1 || y0 >= y1) return;

    // Fast path: pure integer translation, no scaling -> direct copy without resampling.
    const bool integerTranslate = transform.m[0] == 1 && transform.m[1] == 0 && transform.m[3] == 0 &&
                                  transform.m[4] == 1 && transform.m[2] == std::floor(transform.m[2]) &&
                                  transform.m[5] == std::floor(transform.m[5]);
    const int tx = static_cast<int>(transform.m[2]), ty = static_cast<int>(transform.m[5]);

    JobSystem::instance().parallelFor(static_cast<size_t>(y0), static_cast<size_t>(y1), 8, [&](size_t ya, size_t yb) {
        for (size_t y = ya; y < yb; ++y) {
            float* drow = dst.row(static_cast<int>(y));
            for (int x = x0; x < x1; ++x) {
                Color s;
                if (integerTranslate) {
                    int sx = x - tx, sy = static_cast<int>(y) - ty;
                    if (sx < 0 || sy < 0 || sx >= src.width() || sy >= src.height()) continue;
                    s = src.pixel(sx, sy);
                } else {
                    Vec2 p = inv.apply({x + 0.5f, static_cast<float>(y) + 0.5f});
                    if (p.x < -1 || p.y < -1 || p.x > sw + 1 || p.y > sh + 1) continue;
                    s = src.sample(p.x, p.y);
                }
                if (opacity < 1.0f) s = s * opacity;
                if (s.a <= 0.0f && mode != BlendMode::Add) continue;
                blendPixel(drow + static_cast<size_t>(x) * 4, s, mode);
            }
        }
    });
}

std::vector<float> gaussianWeights(float radius) { return gaussianKernelImpl(radius); }

Image gaussianBlur(const Image& src, float radius) {
    if (radius < 0.5f || src.empty()) return src;
    const auto k = gaussianWeights(radius);
    const int half = static_cast<int>(k.size() / 2);
    const int w = src.width(), h = src.height();
    const size_t rowF = static_cast<size_t>(w) * 4;
    Image tmp(w, h), out(w, h);
    auto& js = JobSystem::instance();

    // Same kernel as the GPU path; the work is organised so the compiler vectorises it:
    // taps are the outer loop over contiguous memory, and the symmetric kernel halves the multiplies.
    js.parallelFor(0, static_cast<size_t>(h), 4, [&](size_t ya, size_t yb) {
        std::vector<float> pad(static_cast<size_t>(w + 2 * half) * 4);
        for (size_t y = ya; y < yb; ++y) {
            const float* s = src.row(static_cast<int>(y));
            for (int x = -half; x < w + half; ++x) {  // clamp-to-edge, once per row
                const float* p = s + static_cast<size_t>(std::clamp(x, 0, w - 1)) * 4;
                float* q = pad.data() + static_cast<size_t>(x + half) * 4;
                q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = p[3];
            }
            float* d = tmp.row(static_cast<int>(y));
            const float* c = pad.data() + static_cast<size_t>(half) * 4;
            const float k0 = k[static_cast<size_t>(half)];
            for (size_t j = 0; j < rowF; ++j) d[j] = c[j] * k0;
            for (int i = 1; i <= half; ++i) {
                const float kw = k[static_cast<size_t>(half + i)];
                const float* a = c + static_cast<size_t>(i) * 4;
                const float* b = c - static_cast<size_t>(i) * 4;
                for (size_t j = 0; j < rowF; ++j) d[j] += (a[j] + b[j]) * kw;
            }
        }
    });
    js.parallelFor(0, static_cast<size_t>(h), 4, [&](size_t ya, size_t yb) {
        for (size_t y = ya; y < yb; ++y) {
            float* d = out.row(static_cast<int>(y));
            const float* c = tmp.row(static_cast<int>(y));
            const float k0 = k[static_cast<size_t>(half)];
            for (size_t j = 0; j < rowF; ++j) d[j] = c[j] * k0;
            for (int i = 1; i <= half; ++i) {
                const float kw = k[static_cast<size_t>(half + i)];
                const float* a = tmp.row(std::min(static_cast<int>(y) + i, h - 1));
                const float* b = tmp.row(std::max(static_cast<int>(y) - i, 0));
                for (size_t j = 0; j < rowF; ++j) d[j] += (a[j] + b[j]) * kw;
            }
        }
    });
    return out;
}

void colorAdjust(Image& img, const ColorAdjust& adj) {
    if (adj.isIdentity()) return;
    const float expMul = std::exp2(adj.exposure);
    const float invGamma = adj.gamma > 0 ? 1.0f / adj.gamma : 1.0f;
    constexpr float pivot = 0.18f; // linear mid grey
    JobSystem::instance().parallelFor(0, static_cast<size_t>(img.height()), 16, [&](size_t ya, size_t yb) {
        for (size_t y = ya; y < yb; ++y) {
            float* p = img.row(static_cast<int>(y));
            for (int x = 0; x < img.width(); ++x, p += 4) {
                float a = p[3];
                if (a <= 1e-6f) continue;
                float c[3] = {p[0] / a, p[1] / a, p[2] / a};
                const float tint[3] = {adj.tint.r, adj.tint.g, adj.tint.b};
                for (int i = 0; i < 3; ++i) {
                    float v = c[i] * expMul * tint[i];
                    v = (v - pivot) * adj.contrast + pivot;
                    v += adj.brightness;
                    v = std::max(v, 0.0f);
                    if (adj.gamma != 1.0f) v = std::pow(v, invGamma);
                    c[i] = v;
                }
                float luma = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; // Rec.709
                for (int i = 0; i < 3; ++i) p[i] = std::max(0.0f, luma + (c[i] - luma) * adj.saturation) * a;
            }
        }
    });
}

Image mix(const Image& a, const Image& b, float t) {
    if (a.width() != b.width() || a.height() != b.height()) return t < 0.5f ? a : b;
    Image out(a.width(), a.height());
    const size_t n = a.pixelCount() * 4;
    const float* pa = a.data();
    const float* pb = b.data();
    float* po = out.data();
    JobSystem::instance().parallelFor(0, n, 1 << 16, [&](size_t i0, size_t i1) {
        for (size_t i = i0; i < i1; ++i) po[i] = pa[i] + (pb[i] - pa[i]) * t;
    });
    return out;
}

void fade(Image& img, float opacity) {
    if (opacity >= 1.0f) return;
    const size_t n = img.pixelCount() * 4;
    float* p = img.data();
    JobSystem::instance().parallelFor(0, n, 1 << 16, [&](size_t i0, size_t i1) {
        for (size_t i = i0; i < i1; ++i) p[i] *= opacity;
    });
}

Image resize(const Image& src, int newWidth, int newHeight) {
    if (src.width() == newWidth && src.height() == newHeight) return src;
    const float sx = static_cast<float>(src.width()) / newWidth;
    const float sy = static_cast<float>(src.height()) / newHeight;
    // Exact integer shrink (half / quarter resolution): box average = area-correct and fast.
    const int ix = src.width() / newWidth, iy = src.height() / newHeight;
    if (ix >= 1 && iy >= 1 && (ix > 1 || iy > 1) && ix * newWidth == src.width() && iy * newHeight == src.height()) {
        Image out(newWidth, newHeight);
        const float inv = 1.0f / float(ix * iy);
        // A decoded 8-bit frame is read as it is, a row at a time into a buffer that stays in the cache: expanding all of
        // it to floats first (33 MB for 1080p) cost more than the shrinking.
        const auto bytes = src.srgb8Source();
        const float* const pixels = bytes ? nullptr : src.data();
        const auto& table = rgba8ToFloatTable();
        JobSystem::instance().parallelFor(0, static_cast<size_t>(newHeight), 8, [&](size_t ya, size_t yb) {
            std::vector<float> acc(static_cast<size_t>(newWidth) * 4), line(bytes ? static_cast<size_t>(src.width()) * 4 : 0);
            for (size_t y = ya; y < yb; ++y) {
                std::fill(acc.begin(), acc.end(), 0.0f);
                for (int r = 0; r < iy; ++r) {
                    const size_t from = y * static_cast<size_t>(iy) + static_cast<size_t>(r);
                    if (bytes) {
                        const uint8_t* b = bytes->bytes.data() + from * static_cast<size_t>(bytes->stride);
                        for (size_t i = 0; i < line.size(); i += 4, b += 4) {
                            const float a = table[256 + b[3]];
                            line[i] = table[b[0]] * a;
                            line[i + 1] = table[b[1]] * a;
                            line[i + 2] = table[b[2]] * a;
                            line[i + 3] = a;
                        }
                    }
                    const float* s = bytes ? line.data() : pixels + from * static_cast<size_t>(src.width()) * 4;
                    for (int x = 0; x < newWidth; ++x) {
                        float* a = acc.data() + static_cast<size_t>(x) * 4;
                        const float* p = s + static_cast<size_t>(x * ix) * 4;
                        for (int k = 0; k < ix; ++k, p += 4) { a[0] += p[0]; a[1] += p[1]; a[2] += p[2]; a[3] += p[3]; }
                    }
                }
                float* d = out.row(static_cast<int>(y));
                for (size_t j = 0; j < acc.size(); ++j) d[j] = acc[j] * inv;
            }
        });
        return out;
    }
    const float down = std::max(sx, sy);
    const Image* from = &src;
    Image pre;
    if (down > 2.0f) { // prefilter to avoid aliasing
        pre = gaussianBlur(src, down * 0.5f * 3.0f / 2.0f);
        from = &pre;
    }
    Image out(newWidth, newHeight);
    JobSystem::instance().parallelFor(0, static_cast<size_t>(newHeight), 8, [&](size_t ya, size_t yb) {
        for (size_t y = ya; y < yb; ++y) {
            for (int x = 0; x < newWidth; ++x) {
                float px = std::clamp((x + 0.5f) * sx, 0.5f, from->width() - 0.5f);
                float py = std::clamp((static_cast<float>(y) + 0.5f) * sy, 0.5f, from->height() - 0.5f);
                out.setPixel(x, static_cast<int>(y), from->sample(px, py));
            }
        }
    });
    return out;
}

Image thumbnail(const Image& src, int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    if (src.empty() || width * 2 > src.width() || height * 2 > src.height()) return resize(src, width, height);
    const auto bytes = src.srgb8Source();
    const float* const pixels = bytes ? nullptr : src.data();
    const auto& table = rgba8ToFloatTable();
    // Where each column and row of the thumbnail begins in the picture: every pixel is counted once.
    const auto edges = [](int from, int to) {
        std::vector<int> e(static_cast<size_t>(to) + 1);
        for (int i = 0; i <= to; ++i) e[static_cast<size_t>(i)] = static_cast<int>(static_cast<int64_t>(i) * from / to);
        return e;
    };
    const auto xs = edges(src.width(), width), ys = edges(src.height(), height);
    Image out = Image::uninitialized(width, height);
    float* d = out.data();
    std::vector<float> acc(static_cast<size_t>(width) * 4);
    for (int y = 0; y < height; ++y) {
        std::fill(acc.begin(), acc.end(), 0.0f);
        const int y0 = ys[static_cast<size_t>(y)], y1 = ys[static_cast<size_t>(y) + 1];
        for (int sy = y0; sy < y1; ++sy) {
            const uint8_t* b = bytes ? bytes->bytes.data() + static_cast<size_t>(sy) * static_cast<size_t>(bytes->stride) : nullptr;
            const float* p = bytes ? nullptr : pixels + static_cast<size_t>(sy) * static_cast<size_t>(src.width()) * 4;
            for (int x = 0; x < width; ++x) {
                float r = 0, g = 0, bl = 0, a = 0;
                for (int n = xs[static_cast<size_t>(x) + 1] - xs[static_cast<size_t>(x)]; n > 0; --n) {
                    if (b) {
                        const float k = table[256 + b[3]];
                        r += table[b[0]] * k, g += table[b[1]] * k, bl += table[b[2]] * k, a += k;
                        b += 4;
                    } else {
                        r += p[0], g += p[1], bl += p[2], a += p[3];
                        p += 4;
                    }
                }
                float* to = &acc[static_cast<size_t>(x) * 4];
                to[0] += r, to[1] += g, to[2] += bl, to[3] += a;
            }
        }
        for (int x = 0; x < width; ++x) {
            const float inv = 1.0f / static_cast<float>((y1 - y0) * (xs[static_cast<size_t>(x) + 1] - xs[static_cast<size_t>(x)]));
            for (int c = 0; c < 4; ++c) *d++ = acc[static_cast<size_t>(x * 4 + c)] * inv;
        }
    }
    return out;
}

Image solid(int w, int h, Color c) {
    Color pm{c.r * c.a, c.g * c.a, c.b * c.a, c.a};
    return Image(w, h, pm);
}

Image linearGradient(int w, int h, Color from, Color to, bool vertical) {
    Image img(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float t = vertical ? (h > 1 ? y / float(h - 1) : 0.f) : (w > 1 ? x / float(w - 1) : 0.f);
            Color c = lerp(from, to, t);
            img.setPixel(x, y, {c.r * c.a, c.g * c.a, c.b * c.a, c.a});
        }
    }
    return img;
}

Image checkerboard(int w, int h, int cell, Color a, Color b) {
    Image img(w, h);
    cell = std::max(1, cell);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Color c = ((x / cell + y / cell) % 2) ? b : a;
            img.setPixel(x, y, {c.r * c.a, c.g * c.a, c.b * c.a, c.a});
        }
    return img;
}

void drawCircle(Image& dst, Vec2 center, float radius, Color c) {
    int x0 = std::max(0, static_cast<int>(center.x - radius - 1));
    int x1 = std::min(dst.width(), static_cast<int>(center.x + radius + 2));
    int y0 = std::max(0, static_cast<int>(center.y - radius - 1));
    int y1 = std::min(dst.height(), static_cast<int>(center.y + radius + 2));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            float d = Vec2(x + 0.5f - center.x, y + 0.5f - center.y).length();
            float cov = clamp01(radius - d + 0.5f) * c.a;
            if (cov <= 0) continue;
            blendPixel(dst.row(y) + static_cast<size_t>(x) * 4, {c.r * cov, c.g * cov, c.b * cov, cov},
                       BlendMode::Normal);
        }
}

void drawRect(Image& dst, Vec2 tl, Vec2 size, Color c) {
    int x0 = std::max(0, static_cast<int>(std::floor(tl.x)));
    int x1 = std::min(dst.width(), static_cast<int>(std::ceil(tl.x + size.x)));
    int y0 = std::max(0, static_cast<int>(std::floor(tl.y)));
    int y1 = std::min(dst.height(), static_cast<int>(std::ceil(tl.y + size.y)));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            // Coverage = overlap of pixel square with rect (anti-aliased edges).
            float cx = std::max(0.f, std::min(x + 1.f, tl.x + size.x) - std::max(float(x), tl.x));
            float cy = std::max(0.f, std::min(y + 1.f, tl.y + size.y) - std::max(float(y), tl.y));
            float cov = cx * cy * c.a;
            if (cov <= 0) continue;
            blendPixel(dst.row(y) + static_cast<size_t>(x) * 4, {c.r * cov, c.g * cov, c.b * cov, cov},
                       BlendMode::Normal);
        }
}

float meanAbsDiff(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height()) return 1e9f;
    double sum = 0;
    const size_t n = a.pixelCount() * 4;
    for (size_t i = 0; i < n; ++i) sum += std::fabs(a.data()[i] - b.data()[i]);
    return n ? static_cast<float>(sum / n) : 0.0f;
}

} // namespace ops
} // namespace qd
