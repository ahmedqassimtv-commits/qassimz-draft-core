// Draft Core engine (EffectDraft Suite) - backend-independent GPU operations.
// Every function mirrors the CPU reference in ImageOps.cpp.
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#include "qd/gpu/Gpu.h"
#include "qd/core/JobSystem.h"
#include "qd/core/Log.h"
#include "qd/perf/Stages.h"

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

namespace {
std::atomic<int> g_syncCreations{0};
}  // namespace

int synchronousDeviceCreations() { return g_syncCreations.load(std::memory_order_relaxed); }

std::vector<int> adapterOrder(std::vector<AdapterInfo> adapters) {
    const auto kind = [](const AdapterInfo& a) { return a.software ? 0 : a.discrete ? 2 : 1; };
    std::ranges::stable_sort(adapters, [&](const AdapterInfo& a, const AdapterInfo& b) {
        return kind(a) != kind(b) ? kind(a) > kind(b) : a.memoryBytes > b.memoryBytes;
    });
    std::vector<int> order;
    order.reserve(adapters.size());
    for (const auto& a : adapters) order.push_back(a.index);
    return order;
}

DevicePtr defaultDevice() {
    g_syncCreations.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(g_mutex);
    if (!g_tried) {
        g_tried = true;
        g_device = createDevice(-1);
    }
    return g_device;
}

DevicePtr replaceLostDevice(const DevicePtr& lost) {
    std::lock_guard lock(g_mutex);
    if (g_device && g_device != lost && !g_device->lost()) return g_device;  // another thread has seen to it
    static int replaced = 0;
    if (g_device == lost || (g_device && g_device->lost())) {
        g_device = nullptr;
        if (replaced++ < 3) g_device = createDevice(-1);
        if (g_device) QD_WARN("the graphics device was reset; going on with a new one");
        else QD_ERROR("the graphics device is gone; rendering goes on on the processor");
    }
    return g_device;
}

DevicePtr defaultDeviceIfReady() {
    std::lock_guard lock(g_mutex);
    return g_tried ? g_device : DevicePtr{};
}

void setDefaultDevice(DevicePtr d) {
    std::lock_guard lock(g_mutex);
    g_device = std::move(d);
    g_tried = true;
}


// ---------------------------------------------------------------- compact transfers
namespace {
// Exact half -> float for every bit pattern.
const std::vector<float>& halfTable() {
    static const std::vector<float> t = [] {
        std::vector<float> v(65536);
        for (uint32_t h = 0; h < 65536; ++h) {
            const uint32_t sign = (h & 0x8000u) << 16, exp = (h >> 10) & 0x1Fu, man = h & 0x3FFu;
            uint32_t bits;
            if (exp == 0) {
                if (man == 0) bits = sign;
                else {  // subnormal: normalise
                    int e = -1;
                    uint32_t m = man;
                    do { ++e; m <<= 1; } while (!(m & 0x400u));
                    bits = sign | uint32_t(127 - 15 - e) << 23 | (m & 0x3FFu) << 13;
                }
            } else if (exp == 31) {
                bits = sign | 0x7F800000u | man << 13;
            } else {
                bits = sign | (exp + 127 - 15) << 23 | man << 13;
            }
            std::memcpy(&v[h], &bits, 4);
        }
        return v;
    }();
    return t;
}
// Half -> float in bulk: F16C (8 values per instruction) where the CPU has it, else the exact table.
#if defined(__x86_64__) || defined(_M_X64)
#define QD_X64 1
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
bool hasF16C() {
    int r[4];
    __cpuid(r, 1);
    return (r[2] & (1 << 29)) && (r[2] & (1 << 28));  // F16C and AVX
}
#define QD_F16C_TARGET
#else
#include <cpuid.h>
bool hasF16C() {
    unsigned a, b, c, d;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    return (c & (1u << 29)) && (c & (1u << 28));
}
#define QD_F16C_TARGET __attribute__((target("avx,f16c")))
#endif
#include <immintrin.h>
QD_F16C_TARGET void halfToFloatF16C(const uint16_t* src, float* dst, size_t n) {
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
        _mm256_storeu_ps(dst + i, _mm256_cvtph_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i))));
    const auto& t = halfTable();  // the last few (MSVC has no scalar _cvtsh_ss)
    for (; i < n; ++i) dst[i] = t[src[i]];
}
#endif
void halfToFloat(const uint16_t* src, float* dst, size_t n) {
#ifdef QD_X64
    static const bool f16c = hasF16C();
    if (f16c) {
        halfToFloatF16C(src, dst, n);
        return;
    }
#endif
    const auto& t = halfTable();
    for (size_t i = 0; i < n; ++i) dst[i] = t[src[i]];
}

struct ExpandParams { int w, h, stride, pad; };
struct PackParams { int w, h, pad0, pad1; };
struct PlanesParams { int w, h, yStride, cStride, uAt, vAt, step, pad; float yFrom, yScale, rv, gu, gv, bu; };
} // namespace

TexturePtr Device::uploadFilled(size_t bytes, const std::function<void(uint8_t*)>& fill) {
    std::vector<uint8_t> whole(bytes);
    fill(whole.data());
    return uploadBytes(whole.data(), bytes);
}

TexturePtr Device::uploadPlanes(const Image::Planes& f, int w, int h) {
    const bool together = f.data[2] == nullptr;  // U and V side by side
    const int cw = (w + 1) / 2, ch = (h + 1) / 2, rowOf = together ? cw * 2 : cw;
    const size_t y = size_t(w) * size_t(h), c = size_t(rowOf) * size_t(ch);
    auto packed = uploadFilled(y + c * (together ? 1 : 2), [&](uint8_t* to) {
        const auto plane = [&](int i, int row, int rows) {
            for (int r = 0; r < rows; ++r, to += row) std::memcpy(to, f.data[size_t(i)] + ptrdiff_t(r) * f.stride[size_t(i)], size_t(row));
        };
        plane(0, w, h);
        plane(1, rowOf, ch);
        if (!together) plane(2, rowOf, ch);
    });
    auto out = create(w, h);
    const auto& table = rgba8ToFloatTable();
    PlanesParams p{w, h, w, rowOf, int(y), int(together ? y + 1 : y + c), together ? 2 : 1, 0, f.yFrom, f.yScale, f.rv, f.gu, f.gv, f.bu};
    Dispatch d;
    d.kernel = "yuv_expand";
    d.textures = {out.get(), packed.get()};
    d.params = &p;
    d.paramsSize = sizeof p;
    d.table = std::span<const float>(table.data(), table.size());
    d.groupsX = (w + 15) / 16;
    d.groupsY = (h + 15) / 16;
    dispatch(d);
    return out;
}

TexturePtr Device::uploadImage(const Image& img) {
    if (const auto frame = img.planes()) return uploadPlanes(*frame, img.width(), img.height());
    const auto src = img.srgb8Source();
    if (!src || src->stride % 4 != 0 || src->bytes.size() < size_t(src->stride) * size_t(img.height())) return upload(img);
    auto packed = uploadBytes(src->bytes.data(), size_t(src->stride) * size_t(img.height()));
    auto out = create(img.width(), img.height());
    const auto& table = rgba8ToFloatTable();
    ExpandParams p{img.width(), img.height(), src->stride / 4, 0};
    Dispatch d;
    d.kernel = "rgba8_expand";
    d.textures = {out.get(), packed.get()};
    d.params = &p;
    d.paramsSize = sizeof p;
    d.table = std::span<const float>(table.data(), table.size());
    d.groupsX = (img.width() + 15) / 16;
    d.groupsY = (img.height() + 15) / 16;
    dispatch(d);
    return out;
}

Image Device::downloadHalf(Texture& tex) {
    const int w = tex.width(), h = tex.height();
    const size_t bytes = size_t(w) * size_t(h) * 8;
    auto packed = createBytes(bytes);
    PackParams p{w, h, 0, 0};
    Dispatch d;
    d.kernel = "pack_half";
    d.textures = {packed.get(), &tex};
    d.params = &p;
    d.paramsSize = sizeof p;
    d.groupsX = (w + 15) / 16;
    d.groupsY = (h + 15) / 16;
    dispatch(d);
    if (perf::stageTimingEnabled()) {
        perf::ScopedStage stage(perf::Stage::GpuWait);
        finish();
    }
    perf::ScopedStage stage(perf::Stage::Download);
    Image out = Image::uninitialized(w, h);
    downloadBytes(*packed, bytes, [&](const uint8_t* data) {
        const auto* src = reinterpret_cast<const uint16_t*>(data);
        float* dst = out.data();
        JobSystem::instance().parallelFor(0, size_t(h), 16, [&](size_t y0, size_t y1) {
            const size_t a = y0 * size_t(w) * 4, e = y1 * size_t(w) * 4;
            halfToFloat(src + a, dst + a, e - a);
        });
    });
    return out;
}

TexturePtr Device::packSrgb8(Texture& tex) {
    const int w = tex.width(), h = tex.height();
    auto packed = createBytes(size_t(w) * size_t(h) * 4);
    PackParams p{w, h, 0, 0};
    Dispatch d;
    d.kernel = "pack_srgb8";
    d.textures = {packed.get(), &tex};
    d.params = &p;
    d.paramsSize = sizeof p;
    d.groupsX = (w + 15) / 16;
    d.groupsY = (h + 15) / 16;
    dispatch(d);
    if (perf::stageTimingEnabled()) {
        perf::ScopedStage stage(perf::Stage::GpuWait);
        finish();
    }
    return packed;
}

Image Device::fetchSrgb8(Texture& packed, int w, int h) {
    perf::ScopedStage stage(perf::Stage::Download);
    const size_t bytes = size_t(w) * size_t(h) * 4;
    std::vector<uint8_t> px;
    downloadBytes(packed, bytes, [&](const uint8_t* data) { px.assign(data, data + bytes); });
    return Image::fromRGBA8(std::move(px), w, h, w * 4);
}

Image Device::downloadSrgb8(Texture& tex) { return fetchSrgb8(*packSrgb8(tex), tex.width(), tex.height()); }

Image Device::forWindow(Texture& tex) {
    const int w = tex.width(), h = tex.height();
    const auto packed = packSrgb8(tex);
    if (sharesWithWindows()) {
        perf::ScopedStage stage(perf::Stage::Download);
        if (auto kept = share(*packed, w, h)) return Image::fromCard(std::move(kept), w, h);
    }
    return fetchSrgb8(*packed, w, h);
}
} // namespace qd::gpu
