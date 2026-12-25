#include "qd/core/MemoryBudget.h"
#include "qd/core/SystemInfo.h"
#include "qd/image/Image.h"

#include <cstring>
#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <cmath>
#include <cstdio>

#include "qd/core/JobSystem.h"

namespace qd {

namespace {
const std::array<float, 256>& srgbLut() {
    static const std::array<float, 256> lut = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) t[i] = srgbToLinear(i / 255.0f);
        return t;
    }();
    return lut;
}

// 4096-entry table for linear -> sRGB 8-bit encoding (fast + accurate enough for 8-bit output).
const std::array<uint8_t, 4097>& encodeLut() {
    static const std::array<uint8_t, 4097> lut = [] {
        std::array<uint8_t, 4097> t{};
        for (int i = 0; i <= 4096; ++i) {
            float v = linearToSrgb(i / 4096.0f);
            t[i] = static_cast<uint8_t>(std::lround(clamp01(v) * 255.0f));
        }
        return t;
    }();
    return lut;
}

inline uint8_t encode8(float linear) {
    float c = clamp01(linear);
    return encodeLut()[static_cast<int>(c * 4096.0f + 0.5f)];
}
} // namespace

namespace {
// Exact sRGB curves, and 16385-entry tables with linear interpolation for the hot path.
// Max table error is ~1e-6 (far below one 16-bit code value), outside [0,1] the exact formula is used.
float srgbDecodeExact(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float srgbEncodeExact(float v) {
    if (v <= 0.0f) return 0.0f;
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}
constexpr int kCurveSize = 16384;
constexpr float kHdrMax = 64.0f;  // HDR / glow values above 1.0 get their own table up to 64
struct CurveTables {
    float dec[kCurveSize + 1], enc[kCurveSize + 1], encHdr[kCurveSize + 1];
    CurveTables() {
        for (int i = 0; i <= kCurveSize; ++i) {
            const double x = double(i) / kCurveSize;
            dec[i] = float(x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4));
            enc[i] = float(x <= 0.0031308 ? x * 12.92 : 1.055 * std::pow(x, 1.0 / 2.4) - 0.055);
            const double hx = 1.0 + x * (kHdrMax - 1.0);
            encHdr[i] = float(1.055 * std::pow(hx, 1.0 / 2.4) - 0.055);
        }
    }
};
const CurveTables& curves() {
    static const CurveTables t;
    return t;
}
inline float lookup(const float* table, float v) {
    const float f = v * kCurveSize;
    const int i = static_cast<int>(f);
    const float t = f - static_cast<float>(i);
    return table[i] + (table[i + 1] - table[i]) * t;
}
} // namespace

float srgbToLinear(float v) {
    if (v >= 0.0f && v < 1.0f) return lookup(curves().dec, v);
    if (v == 1.0f) return 1.0f;
    return srgbDecodeExact(v);
}

float linearToSrgb(float v) {
    if (v <= 0.0f) return 0.0f;
    // The linear toe is exact and the table's steepest region; compute it directly.
    if (v <= 0.0031308f) return v * 12.92f;
    if (v < 1.0f) return lookup(curves().enc, v);
    if (v == 1.0f) return 1.0f;
    if (v < kHdrMax) return lookup(curves().encHdr, (v - 1.0f) / (kHdrMax - 1.0f));
    return srgbEncodeExact(v);
}

namespace detail {
namespace {
constexpr size_t kPooledMin = size_t(4) << 20;
struct FramePool {
    std::mutex mutex;
    std::multimap<size_t, void*> free;
    size_t bytes = 0, limit = memory::recycledLimitFor(sys::systemInfo().ramBytes);
    ~FramePool() {
        for (auto& [n, p] : free) ::operator delete(p);
    }
};
FramePool& framePool() {
    static FramePool* p = new FramePool;  // never destroyed: images may outlive static destruction
    return *p;
}
} // namespace

void* frameAlloc(size_t bytes) {
    if (bytes >= kPooledMin) {
        auto& fp = framePool();
        std::lock_guard lk(fp.mutex);
        if (auto it = fp.free.find(bytes); it != fp.free.end()) {
            void* p = it->second;
            fp.free.erase(it);
            fp.bytes -= bytes;
            return p;
        }
    }
    return ::operator new(bytes);
}

void frameFree(void* p, size_t bytes) noexcept {
    if (!p) return;
    if (bytes >= kPooledMin) {
        auto& fp = framePool();
        std::lock_guard lk(fp.mutex);
        if (fp.bytes + bytes <= fp.limit) {
            fp.free.emplace(bytes, p);
            fp.bytes += bytes;
            return;
        }
        // Full: drop the oldest-sized blocks of other sizes first so the current size keeps recycling.
        while (!fp.free.empty() && fp.bytes + bytes > fp.limit) {
            auto it = fp.free.begin();
            if (it->first == bytes) it = std::prev(fp.free.end());
            fp.bytes -= it->first;
            ::operator delete(it->second);
            fp.free.erase(it);
        }
        if (fp.bytes + bytes <= fp.limit) {
            fp.free.emplace(bytes, p);
            fp.bytes += bytes;
            return;
        }
    }
    ::operator delete(p);
}

void setFramePoolLimit(size_t bytes) {
    auto& fp = framePool();
    std::lock_guard lk(fp.mutex);
    fp.limit = bytes;
    while (fp.bytes > fp.limit && !fp.free.empty()) {
        auto it = fp.free.begin();
        fp.bytes -= it->first;
        ::operator delete(it->second);
        fp.free.erase(it);
    }
}

void releaseFramePool() {
    auto& fp = framePool();
    std::lock_guard lk(fp.mutex);
    for (auto& [n, p] : fp.free) ::operator delete(p);
    fp.free.clear();
    fp.bytes = 0;
}

size_t framePoolBytes() {
    auto& fp = framePool();
    std::lock_guard lk(fp.mutex);
    return fp.bytes;
}
} // namespace detail

Image::Image(int width, int height, Color fill)
    : m_width(width), m_height(height), m_pixels(static_cast<size_t>(std::max(0, width)) * std::max(0, height) * 4) {
    this->fill(fill);
}

Image Image::uninitialized(int width, int height) {
    Image img;
    img.m_width = width;
    img.m_height = height;
    img.m_pixels.resize(static_cast<size_t>(std::max(0, width)) * std::max(0, height) * 4);
    return img;
}

Color Image::pixel(int x, int y) const {
    const float* p = data() + (static_cast<size_t>(y) * m_width + x) * 4;
    return {p[0], p[1], p[2], p[3]};
}

void Image::setPixel(int x, int y, Color c) {
    float* p = data() + (static_cast<size_t>(y) * m_width + x) * 4;
    p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = c.a;
}

void Image::fill(Color c) {
    float* const px = data();
    auto rows = [&](size_t y0, size_t y1) {
        float* p = px + y0 * static_cast<size_t>(m_width) * 4;
        float* e = px + y1 * static_cast<size_t>(m_width) * 4;
        for (; p < e; p += 4) { p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = c.a; }
    };
    // Large frames: fill (and fault the fresh pages in) on all cores.
    if (pixelCount() >= (size_t(1) << 18)) JobSystem::instance().parallelFor(0, size_t(m_height), 16, rows);
    else rows(0, size_t(std::max(0, m_height)));
}

Color Image::sample(float x, float y) const {
    float fx = x - 0.5f, fy = y - 0.5f;
    int x0 = static_cast<int>(std::floor(fx));
    int y0 = static_cast<int>(std::floor(fy));
    float tx = fx - x0, ty = fy - y0;
    auto fetch = [&](int px, int py) -> Color {
        if (px < 0 || py < 0 || px >= m_width || py >= m_height) return {0, 0, 0, 0};
        return pixel(px, py);
    };
    Color a = fetch(x0, y0), b = fetch(x0 + 1, y0), c = fetch(x0, y0 + 1), d = fetch(x0 + 1, y0 + 1);
    return lerp(lerp(a, b, tx), lerp(c, d, tx), ty);
}

const std::array<float, 512>& rgba8ToFloatTable() {
    static const std::array<float, 512> t = [] {
        std::array<float, 512> v{};
        for (int i = 0; i < 256; ++i) v[i] = srgbLut()[i];
        for (int i = 0; i < 256; ++i) v[256 + i] = i / 255.0f;
        return v;
    }();
    return t;
}

namespace {
void expandRows(const uint8_t* src, int width, int height, int strideBytes, float* dst) {
    const auto& lut = srgbLut();
    const auto& alpha = rgba8ToFloatTable();
    JobSystem::instance().parallelFor(0, static_cast<size_t>(height), 16, [&](size_t y0, size_t y1) {
        for (size_t y = y0; y < y1; ++y) {
            const uint8_t* s = src + y * static_cast<size_t>(strideBytes);
            float* d = dst + y * static_cast<size_t>(width) * 4;
            for (int x = 0; x < width; ++x, s += 4, d += 4) {
                const float a = alpha[256 + s[3]];  // = s[3] / 255 (the GPU expands with this table)
                d[0] = lut[s[0]] * a;
                d[1] = lut[s[1]] * a;
                d[2] = lut[s[2]] * a;
                d[3] = a;
            }
        }
    });
}

// One image is expanded by one thread; who else wants it waits. Few locks for all images: expanding takes no other
// lock, and parallelFor's caller does whatever chunks a busy pool leaves, so nothing here can wait in a circle.
std::mutex& expandLock(const void* image) {
    static std::array<std::mutex, 16> locks;
    return locks[(reinterpret_cast<uintptr_t>(image) >> 6) % locks.size()];
}
} // namespace

void Image::expand() const {
    std::lock_guard lock(expandLock(this));
    if (!m_unexpanded.get()) return;
    fetchLocked();
    m_pixels.resize(pixelCount() * 4);
    expandRows(m_srgb8->bytes.data(), m_width, m_height, m_srgb8->stride, m_pixels.data());
    m_unexpanded.clear();
}

void Image::fetchLocked() const {
    if (!m_elsewhere.get()) return;
    auto s = std::make_shared<Srgb8>();
    s->bytes = m_card ? m_card->pixels() : m_planes->pixels();
    s->bytes.resize(pixelCount() * 4);  // a card that is gone leaves black, not a read past the end
    s->stride = m_width * 4;
    m_srgb8 = std::move(s);
    m_elsewhere.clear();
}

void Image::fetch() const {
    std::lock_guard lock(expandLock(this));
    fetchLocked();
}

Image Image::fromCard(std::shared_ptr<const OnCard> picture, int width, int height) {
    Image img;
    img.m_width = width;
    img.m_height = height;
    img.m_card = std::move(picture);
    if (img.empty() || !img.m_card) return img;
    img.m_unexpanded.set();
    img.m_elsewhere.set();
    return img;
}

Image Image::fromPlanes(std::shared_ptr<const Planes> frame, int width, int height) {
    Image img;
    img.m_width = width;
    img.m_height = height;
    img.m_planes = std::move(frame);
    if (img.empty() || !img.m_planes) return img;
    img.m_unexpanded.set();
    img.m_elsewhere.set();
    return img;
}

Image::Image(const Image& other) { *this = other; }

Image& Image::operator=(const Image& other) {
    if (this == &other) return *this;
    std::unique_lock lock(expandLock(&other), std::defer_lock);
    if (other.m_unexpanded.get()) lock.lock();  // another thread may be filling its floats right now
    m_width = other.m_width;
    m_height = other.m_height;
    m_card = other.m_card;
    m_planes = other.m_planes;
    m_srgb8 = other.m_srgb8;
    m_srgb8Stale = other.m_srgb8Stale;
    const bool unexpanded = other.m_unexpanded.get();
    if (unexpanded) m_pixels.clear();
    else m_pixels = other.m_pixels;
    m_unexpanded = other.m_unexpanded;
    m_elsewhere = other.m_elsewhere;
    return *this;
}

Image Image::fromRGBA8(std::vector<uint8_t>&& src, int width, int height, int strideBytes) {
    Image img;
    img.m_width = width;
    img.m_height = height;
    auto s = std::make_shared<Srgb8>();
    s->bytes = std::move(src);
    s->stride = strideBytes;
    img.m_srgb8 = std::move(s);
    if (img.empty()) return img;
    img.m_unexpanded.set();
    return img;
}

Image Image::fromRGBA8(const uint8_t* src, int width, int height, int strideBytes) {
    Image img = Image::uninitialized(width, height);
    expandRows(src, width, height, strideBytes, img.data());
    return img;
}

void Image::toRGBA8(uint8_t* dst, int strideBytes) const {
    if (const auto src = srgb8Source()) {  // it is 8-bit already
        for (int y = 0; y < m_height; ++y)
            std::memcpy(dst + static_cast<size_t>(y) * static_cast<size_t>(strideBytes),
                        src->bytes.data() + static_cast<size_t>(y) * static_cast<size_t>(src->stride), static_cast<size_t>(m_width) * 4);
        return;
    }
    JobSystem::instance().parallelFor(0, static_cast<size_t>(m_height), 16, [&](size_t y0, size_t y1) {
        for (size_t y = y0; y < y1; ++y) {
            const float* s = row(static_cast<int>(y));
            uint8_t* d = dst + y * static_cast<size_t>(strideBytes);
            for (int x = 0; x < m_width; ++x, s += 4, d += 4) {
                float a = s[3];
                float inv = a > 1e-6f ? 1.0f / a : 0.0f;
                d[0] = encode8(s[0] * inv);
                d[1] = encode8(s[1] * inv);
                d[2] = encode8(s[2] * inv);
                d[3] = static_cast<uint8_t>(std::lround(clamp01(a) * 255.0f));
            }
        }
    });
}

Result<void> Image::writePPM(const std::string& path) const {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return makeError("cannot open " + path);
    std::fprintf(f, "P6\n%d %d\n255\n", m_width, m_height);
    std::vector<uint8_t> rgba(pixelCount() * 4);
    toRGBA8(rgba.data(), m_width * 4);
    std::vector<uint8_t> rgb(pixelCount() * 3);
    for (size_t i = 0; i < pixelCount(); ++i) {
        rgb[i * 3] = rgba[i * 4];
        rgb[i * 3 + 1] = rgba[i * 4 + 1];
        rgb[i * 3 + 2] = rgba[i * 4 + 2];
    }
    std::fwrite(rgb.data(), 1, rgb.size(), f);
    std::fclose(f);
    return {};
}

} // namespace qd
