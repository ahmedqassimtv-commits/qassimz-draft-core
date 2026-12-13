// Compact GPU transfers: 8-bit uploads expanded on the card, half-float downloads.
#include <cmath>
#include <cstdio>
#include <functional>

#include "qd/gpu/Gpu.h"
#include "qd/image/ImageOps.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define GTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define GCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
std::vector<uint8_t> pattern(int w, int h, int stride) {
    std::vector<uint8_t> v(size_t(stride) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = v.data() + size_t(y) * stride + x * 4;
            p[0] = uint8_t(x * 7 + y), p[1] = uint8_t(x * 3 + y * 5), p[2] = uint8_t(255 - x), p[3] = uint8_t((x * y) % 256);
        }
    return v;
}
float maxDiff(const Image& a, const Image& b) {
    float m = 0;
    for (size_t i = 0; i < a.pixelCount() * 4; ++i) m = std::max(m, std::abs(a.data()[i] - b.data()[i]));
    return m;
}
} // namespace

GTEST(gpu_rgba8_upload_is_identical_to_cpu_expansion) {
    const int w = 333, h = 77, stride = 1344;  // padded rows, odd width
    auto bytes = pattern(w, h, stride);
    const Image cpu = Image::fromRGBA8(bytes.data(), w, h, stride);
    Image kept = Image::fromRGBA8(std::vector<uint8_t>(bytes), w, h, stride);
    GCHECK(kept.srgb8Source() != nullptr && kept.srgb8Source()->stride == stride);
    GCHECK(maxDiff(cpu, kept) == 0.0f);
    Image changed = kept;
    changed.row(0)[0] = 0.5f;  // any write drops the 8-bit source
    GCHECK(changed.srgb8Source() == nullptr && kept.srgb8Source() != nullptr);
    Image filled = kept;
    filled.fill(Color(0, 0, 0, 1));
    GCHECK(filled.srgb8Source() == nullptr);

    auto dev = gpu::defaultDevice();
    if (!dev) { std::printf("  (no GPU - skipped)\n"); return; }
    auto t = dev->uploadImage(kept);
    const Image back = dev->download(*t);
    const float d = maxDiff(cpu, back);
    std::printf("  8-bit upload: max diff %g\n", d);
    GCHECK(back.width() == w && back.height() == h && d <= 1e-7f);
}

GTEST(gpu_half_download_keeps_range_and_precision) {
    auto dev = gpu::defaultDevice();
    if (!dev) { std::printf("  (no GPU - skipped)\n"); return; }
    Image img = Image::uninitialized(129, 65);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            float* p = img.row(y) + x * 4;
            p[0] = float(x) / 128.0f;           // 0..1
            p[1] = float(y) / 16.0f;            // overs up to 4 (grading, HDR)
            p[2] = 1e-4f * float(x);            // deep shadows
            p[3] = 1.0f - float(y) / 64.0f;
        }
    auto t = dev->upload(img);
    const Image full = dev->download(*t);
    const Image half = dev->downloadHalf(*t);
    GCHECK(half.width() == img.width() && half.height() == img.height());
    float worstRel = 0, worstAbs = 0;
    for (size_t i = 0; i < img.pixelCount() * 4; ++i) {
        const float a = full.data()[i], b = half.data()[i];
        worstAbs = std::max(worstAbs, std::abs(a - b));
        if (std::abs(a) > 1e-3f) worstRel = std::max(worstRel, std::abs(a - b) / std::abs(a));
    }
    std::printf("  half download: max relative %g, max absolute %g\n", worstRel, worstAbs);
    GCHECK(worstRel <= 1e-3f);           // 10-bit mantissa (within one half step, any rounding mode)
    GCHECK(worstAbs <= 4.0f * 1e-3f);    // largest values (4.0): one half step
    GCHECK(std::abs(half.pixel(64, 64).g - 4.0f) < 1e-6f);  // overs survive
}
