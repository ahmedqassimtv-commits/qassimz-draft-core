// Draft Core engine (Qassimz Draft) - backend-independent GPU operations.
// Every function mirrors the CPU reference in ImageOps.cpp.
#include <algorithm>
#include <cmath>
#include <mutex>

#include "qd/gpu/Gpu.h"

namespace qd::gpu {

namespace {
int groups(int n, int local) { return (n + local - 1) / local; }
}

void Device::fill(Texture& dst, Color c) {
    struct { int w, h, p0, p1; float r, g, b, a; } pc{dst.width(), dst.height(), 0, 0, c.r, c.g, c.b, c.a};
    dispatch({"fill", {&dst}, &pc, sizeof(pc), {}, groups(dst.width(), 16), groups(dst.height(), 16)});
}

void Device::composite(Texture& dst, Texture& src, const Mat3& transform, float opacity, BlendMode mode) {
    if (opacity <= 0.0f) return;
    opacity = std::min(opacity, 1.0f); // same clamp as the CPU reference
    Mat3 inv;
    if (!transform.inverse(inv)) return;
    const float sw = float(src.width()), sh = float(src.height());
    Vec2 corners[4] = {transform.apply({0, 0}), transform.apply({sw, 0}), transform.apply({0, sh}), transform.apply({sw, sh})};
    float minX = corners[0].x, maxX = corners[0].x, minY = corners[0].y, maxY = corners[0].y;
    for (auto& c : corners) {
        minX = std::min(minX, c.x); maxX = std::max(maxX, c.x);
        minY = std::min(minY, c.y); maxY = std::max(maxY, c.y);
    }
    const int x0 = std::max(0, int(std::floor(minX)) - 1), x1 = std::min(dst.width(), int(std::ceil(maxX)) + 1);
    const int y0 = std::max(0, int(std::floor(minY)) - 1), y1 = std::min(dst.height(), int(std::ceil(maxY)) + 1);
    if (x0 >= x1 || y0 >= y1) return;
    struct {
        int dw, dh, sw, sh, x0, y0, x1, y1;
        float a, b, tx, c, d, ty, opacity;
        int mode;
    } pc{dst.width(), dst.height(), src.width(), src.height(), x0, y0, x1, y1,
         inv.m[0], inv.m[1], inv.m[2], inv.m[3], inv.m[4], inv.m[5], opacity, static_cast<int>(mode)};
    dispatch({"composite", {&dst, &src}, &pc, sizeof(pc), {}, groups(x1 - x0, 16), groups(y1 - y0, 16)});
}

TexturePtr Device::gaussianBlur(Texture& src, float radius) {
    if (radius < 0.5f) return copy(src);
    const std::vector<float> k = ops::gaussianWeights(radius);
    const int half = static_cast<int>(k.size() / 2);
    auto tmp = create(src.width(), src.height());
    auto out = create(src.width(), src.height());
    struct { int w, h, half, pad; } pc{src.width(), src.height(), half, 0};
    const int gx = groups(src.width(), 16), gy = groups(src.height(), 16);
    dispatch({"blur_h", {tmp.get(), &src}, &pc, sizeof(pc), k, gx, gy});
    dispatch({"blur_v", {out.get(), tmp.get()}, &pc, sizeof(pc), k, gx, gy});
    return out;
}

void Device::colorAdjust(Texture& img, const ColorAdjust& adj) {
    if (adj.isIdentity()) return;
    struct {
        int w, h, gammaOn, pad;
        float expMul, brightness, contrast, saturation, invGamma, tr, tg, tb;
    } pc{img.width(), img.height(), adj.gamma != 1.0f ? 1 : 0, 0,
         std::exp2(adj.exposure), adj.brightness, adj.contrast, adj.saturation,
         adj.gamma > 0 ? 1.0f / adj.gamma : 1.0f, adj.tint.r, adj.tint.g, adj.tint.b};
    dispatch({"color_adjust", {&img}, &pc, sizeof(pc), {}, groups(img.width(), 16), groups(img.height(), 16)});
}

TexturePtr Device::mix(Texture& a, Texture& b, float t) {
    auto out = create(a.width(), a.height());
    struct { int n, p0, p1, p2; float t; } pc{a.width() * a.height() * 4, 0, 0, 0, t};
    dispatch({"mix", {out.get(), &a, &b}, &pc, sizeof(pc), {}, groups(pc.n, 256), 1});
    return out;
}

TexturePtr Device::copy(Texture& src) {
    auto out = create(src.width(), src.height());
    struct { int n; } pc{src.width() * src.height() * 4};
    dispatch({"copy", {out.get(), &src}, &pc, sizeof(pc), {}, groups(pc.n, 256), 1});
    return out;
}

void Device::pixelOp(Texture& img, int op, std::span<const float> p, std::span<const float> table) {
    struct { int w, h, op, pad; float p[16]; } pc{img.width(), img.height(), op, 0, {}};
    std::copy_n(p.begin(), std::min<size_t>(p.size(), 16), pc.p);
    dispatch({"pixel_ops", {&img}, &pc, sizeof(pc), table, groups(img.width(), 16), groups(img.height(), 16)});
}

// ---------------------------------------------------------------- default device
namespace {
std::mutex g_mutex;
DevicePtr g_device;
bool g_tried = false;
} // namespace

DevicePtr defaultDevice() {
    std::lock_guard lock(g_mutex);
    if (!g_tried) {
        g_tried = true;
        g_device = createDevice(-1);
    }
    return g_device;
}

void setDefaultDevice(DevicePtr d) {
    std::lock_guard lock(g_mutex);
    g_device = std::move(d);
    g_tried = true;
}

} // namespace qd::gpu
