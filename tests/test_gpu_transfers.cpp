// Compact GPU transfers: 8-bit uploads expanded on the card, half-float downloads.
#include <array>
#include <thread>
#include <cstring>
#include <atomic>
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

// What a window shows, packed on the card: the same bytes the CPU makes of the same picture, to one level.
GTEST(gpu_srgb8_download_is_what_the_cpu_shows) {
    auto dev = gpu::defaultDevice();
    if (!dev) { std::printf("  (no GPU - skipped)\n"); return; }
    Image img = Image::uninitialized(131, 67);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            float* p = img.row(y) + x * 4;
            const float a = y < 40 ? 1.0f : 1.0f - float(y - 40) / 26.0f;  // to fully transparent
            p[0] = float(x) / 130.0f * a;
            p[1] = float(x) / 4000.0f * a;    // the dark toe
            p[2] = float(y) / 50.0f * a;      // over 1: clipped
            p[3] = a;
        }
    const size_t bytes = img.pixelCount() * 4;
    std::vector<uint8_t> cpu(bytes), card(bytes);
    img.toRGBA8(cpu.data(), img.width() * 4);
    const Image back = dev->downloadSrgb8(*dev->upload(img));
    GCHECK(back.width() == img.width() && back.height() == img.height());
    back.toRGBA8(card.data(), img.width() * 4);
    int worst = 0;
    for (size_t i = 0; i < bytes; ++i) worst = std::max(worst, std::abs(int(cpu[i]) - int(card[i])));
    std::printf("  8-bit download: max difference %d\n", worst);
    GCHECK(worst <= 1);
}

// A decoded 8-bit frame makes its floats when they are asked for: whoever asks first, from however many threads, and
// whichever copy, sees what the direct conversion makes; writing afterwards never touches the 8-bit source.
GTEST(image_8bit_floats_are_made_once_and_the_same) {
    const int w = 97, h = 260, stride = 97 * 4 + 12;
    std::vector<uint8_t> px(size_t(stride) * h);
    for (size_t i = 0; i < px.size(); ++i) px[i] = uint8_t(i * 37 + i / 251);
    const Image direct = Image::fromRGBA8(px.data(), w, h, stride);
    const Image lazy = Image::fromRGBA8(std::vector<uint8_t>(px), w, h, stride);
    const Image halfLazy = ops::resize(lazy, 97, 130), halfDirect = ops::resize(direct, 97, 130);
    GCHECK(std::memcmp(halfLazy.data(), halfDirect.data(), halfDirect.pixelCount() * 16) == 0);
    std::vector<Image> copies(4);
    std::vector<std::thread> threads;
    std::atomic<int> same{0};
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&, t] {
            if (t % 2) copies[size_t(t / 2)] = lazy;
            const Image& mine = t % 2 ? copies[size_t(t / 2)] : lazy;
            if (std::memcmp(mine.data(), direct.data(), direct.pixelCount() * 16) == 0) ++same;
        });
    for (auto& t : threads) t.join();
    GCHECK(same == 8);
    Image changed = lazy;
    changed.setPixel(3, 4, {0.5f, 0, 0, 1});
    GCHECK(!changed.srgb8Source() && lazy.srgb8Source());
    GCHECK(changed.pixel(3, 4).r == 0.5f && std::memcmp(changed.row(5), direct.row(5), size_t(w) * 16) == 0);
    std::vector<uint8_t> out(size_t(w) * h * 4);
    lazy.toRGBA8(out.data(), w * 4);
    GCHECK(std::memcmp(out.data() + size_t(w) * 4, px.data() + stride, size_t(w) * 4) == 0);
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

// A thumbnail is the average of what it covers: the light of the picture is kept, from 8 bits as from floats, and a
// size that does not divide the picture leaves nothing out.
GTEST(image_thumbnail_keeps_the_light) {
    const int w = 640, h = 360;
    std::vector<uint8_t> px(size_t(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &px[(size_t(y) * w + size_t(x)) * 4];
            p[0] = uint8_t(x * 255 / w), p[1] = uint8_t(y * 255 / h), p[2] = uint8_t((x / 3 + y) % 2 * 255), p[3] = 255;
        }
    const Image floats = Image::fromRGBA8(px.data(), w, h, w * 4), bytes = Image::fromRGBA8(std::move(px), w, h, w * 4);
    const auto mean = [](const Image& i) {
        double m[4] = {};
        for (size_t n = 0; n < i.pixelCount() * 4; ++n) m[n % 4] += i.data()[n];
        return std::array<double, 4>{m[0] / double(i.pixelCount()), m[1] / double(i.pixelCount()), m[2] / double(i.pixelCount()), m[3] / double(i.pixelCount())};
    };
    const Image a = ops::thumbnail(bytes, 97, 55), b = ops::thumbnail(floats, 97, 55);
    GCHECK(a.width() == 97 && a.height() == 55);
    GCHECK(std::memcmp(a.data(), b.data(), a.pixelCount() * 16) == 0);
    const auto full = mean(floats), small = mean(a);
    for (size_t c = 0; c < 4; ++c) GCHECK(std::abs(full[c] - small[c]) < 0.004);
    GCHECK(ops::thumbnail(floats, 500, 300).width() == 500);
}
