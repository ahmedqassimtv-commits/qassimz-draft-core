#include "filters/filter_engine.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ps {

namespace {
constexpr float kPiF = 3.14159265358979323846f;
inline uint32_t hashU32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
} // namespace

TiledCanvas FilterEngine::gaussianBlur(const TiledCanvas& src, float sigma) {
    if (src.empty() || sigma <= 0.1f) return src;
    int r = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> k(static_cast<size_t>(2 * r + 1));
    float sum = 0.0f;
    for (int i = -r; i <= r; ++i) {
        k[static_cast<size_t>(i + r)] = std::exp(-(i * i) / (2.0f * sigma * sigma));
        sum += k[static_cast<size_t>(i + r)];
    }
    for (auto& v : k) v /= sum;

    const int w = src.width(), h = src.height();
    TiledCanvas tmp(w, h), out(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float cr = 0, cg = 0, cb = 0, ca = 0;
            for (int i = -r; i <= r; ++i) {
                int sx = std::max(0, std::min(w - 1, x + i));
                ColorRGBA p = src.getPixel(sx, y);
                float wt = k[static_cast<size_t>(i + r)];
                cr += p.r * wt; cg += p.g * wt; cb += p.b * wt; ca += p.a * wt;
            }
            tmp.setPixel(x, y, ColorRGBA{cr, cg, cb, ca});
        }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float cr = 0, cg = 0, cb = 0, ca = 0;
            for (int i = -r; i <= r; ++i) {
                int sy = std::max(0, std::min(h - 1, y + i));
                ColorRGBA p = tmp.getPixel(x, sy);
                float wt = k[static_cast<size_t>(i + r)];
                cr += p.r * wt; cg += p.g * wt; cb += p.b * wt; ca += p.a * wt;
            }
            out.setPixel(x, y, ColorRGBA{cr, cg, cb, ca});
        }
    }
    return out;
}

TiledCanvas FilterEngine::motionBlur(const TiledCanvas& src, float angleDeg, float distancePx, int samples) {
    if (src.empty() || distancePx <= 0.1f || samples <= 1) return src;
    float rad = angleDeg * (kPiF / 180.0f);
    float dx = std::cos(rad) * distancePx, dy = std::sin(rad) * distancePx;
    TiledCanvas out(src.width(), src.height());
    float inv = 1.0f / static_cast<float>(samples);
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int i = 0; i < samples; ++i) {
                float t = static_cast<float>(i) / (samples - 1) - 0.5f;
                ColorRGBA p = src.sampleBilinear(x + dx * t, y + dy * t, true);
                r += p.r; g += p.g; b += p.b; a += p.a;
            }
            out.setPixel(x, y, ColorRGBA{r * inv, g * inv, b * inv, a * inv});
        }
    }
    return out;
}

TiledCanvas FilterEngine::unsharpMask(const TiledCanvas& src, float amount, float sigma, float threshold) {
    TiledCanvas blur = gaussianBlur(src, sigma);
    TiledCanvas out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            ColorRGBA s = src.getPixel(x, y), b = blur.getPixel(x, y);
            auto f = [&](float sv, float bv) {
                float d = sv - bv;
                return (std::abs(d) < threshold) ? sv : clamp01(sv + d * amount);
            };
            out.setPixel(x, y, ColorRGBA{f(s.r, b.r), f(s.g, b.g), f(s.b, b.b), s.a});
        }
    }
    return out;
}

TiledCanvas FilterEngine::highPass(const TiledCanvas& src, float radiusSigma) {
    TiledCanvas blur = gaussianBlur(src, radiusSigma);
    TiledCanvas out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            ColorRGBA s = src.getPixel(x, y), b = blur.getPixel(x, y);
            out.setPixel(x, y, ColorRGBA{
                clamp01(0.5f + (s.r - b.r)), clamp01(0.5f + (s.g - b.g)), clamp01(0.5f + (s.b - b.b)), s.a});
        }
    }
    return out;
}

TiledCanvas FilterEngine::surfaceBlur(const TiledCanvas& src, int r, float threshold) {
    if (src.empty() || r <= 0) return src;
    TiledCanvas out(src.width(), src.height());
    float invT = 1.0f / std::max(0.01f, threshold);
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            ColorRGBA c = src.getPixel(x, y);
            float sr = 0, sg = 0, sb = 0, wr = 0, wg = 0, wb = 0;
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    ColorRGBA n = src.getPixel(std::max(0, std::min(src.width() - 1, x + dx)),
                                               std::max(0, std::min(src.height() - 1, y + dy)));
                    float w1 = std::max(0.0f, 1.0f - std::abs(n.r - c.r) * invT);
                    float w2 = std::max(0.0f, 1.0f - std::abs(n.g - c.g) * invT);
                    float w3 = std::max(0.0f, 1.0f - std::abs(n.b - c.b) * invT);
                    sr += n.r * w1; wr += w1;
                    sg += n.g * w2; wg += w2;
                    sb += n.b * w3; wb += w3;
                }
            }
            out.setPixel(x, y, ColorRGBA{sr / std::max(1e-4f, wr), sg / std::max(1e-4f, wg), sb / std::max(1e-4f, wb), c.a});
        }
    }
    return out;
}

TiledCanvas FilterEngine::median(const TiledCanvas& src, int r) {
    if (src.empty() || r <= 0) return src;
    TiledCanvas out(src.width(), src.height());
    std::vector<float> rs, gs, bs;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            rs.clear(); gs.clear(); bs.clear();
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    ColorRGBA n = src.getPixel(std::max(0, std::min(src.width() - 1, x + dx)),
                                               std::max(0, std::min(src.height() - 1, y + dy)));
                    rs.push_back(n.r); gs.push_back(n.g); bs.push_back(n.b);
                }
            }
            size_t mid = rs.size() / 2;
            std::nth_element(rs.begin(), rs.begin() + mid, rs.end());
            std::nth_element(gs.begin(), gs.begin() + mid, gs.end());
            std::nth_element(bs.begin(), bs.begin() + mid, bs.end());
            out.setPixel(x, y, ColorRGBA{rs[mid], gs[mid], bs[mid], src.getPixel(x, y).a});
        }
    }
    return out;
}

TiledCanvas FilterEngine::addNoise(const TiledCanvas& src, float amount, bool mono, uint32_t seed) {
    TiledCanvas out(src.width(), src.height());
    auto rnd = [&](int x, int y, int c) {
        uint32_t h = hashU32(static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(c) * 1442695041u + seed);
        return ((h & 0xFFFFu) / 32767.5f - 1.0f) * amount;
    };
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            ColorRGBA s = src.getPixel(x, y);
            float nr = rnd(x, y, 0);
            float ng = mono ? nr : rnd(x, y, 1);
            float nb = mono ? nr : rnd(x, y, 2);
            out.setPixel(x, y, ColorRGBA{clamp01(s.r + nr), clamp01(s.g + ng), clamp01(s.b + nb), s.a});
        }
    }
    return out;
}

TiledCanvas FilterEngine::liquifyPush(const TiledCanvas& src, float cx, float cy, float radiusPx, float pushDx, float pushDy) {
    if (src.empty() || radiusPx <= 1.0f) return src;
    TiledCanvas out(src.width(), src.height());
    float r2 = radiusPx * radiusPx;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float dx = x - cx, dy = y - cy;
            float d2 = dx * dx + dy * dy;
            if (d2 < r2) {
                float falloff = (1.0f - d2 / r2);
                falloff *= falloff;
                out.setPixel(x, y, src.sampleBilinear(x - pushDx * falloff, y - pushDy * falloff, true));
            } else {
                out.setPixel(x, y, src.getPixel(x, y));
            }
        }
    }
    return out;
}

} // namespace ps
