// GPU backend tests: every GPU kernel must match the CPU reference.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "qd/gpu/Gpu.h"

using namespace qd;

// Reuse the tiny framework from test_main.cpp
void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define GTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define GCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
Image testImage(int w, int h) {
    Image img = ops::linearGradient(w, h, Color(0.9f, 0.1f, 0.2f, 1), Color(0.1f, 0.4f, 0.95f, 1));
    ops::drawCircle(img, Vec2(w * 0.4f, h * 0.5f), h * 0.3f, Color(1, 0.8f, 0.1f, 0.7f));
    ops::drawRect(img, Vec2(5.5f, 3.25f), Vec2(w * 0.3f, h * 0.2f), Color(0.2f, 1, 0.3f, 0.5f));
    return img;
}
} // namespace

GTEST(gpu_matches_cpu_reference) {
    auto dev = gpu::defaultDevice();
    if (!dev) { std::printf("  (no GPU/driver available - skipped)\n"); return; }
    std::printf("  device: %s [%s, %s]\n", dev->info().name.c_str(), dev->info().vendor.c_str(), dev->info().api.c_str());
    const Image src = testImage(97, 61); // odd sizes catch edge bugs

    // composite with rotation + scale + every blend mode
    Transform2D tr;
    tr.position = {50, 30}; tr.anchor = {48, 30}; tr.scale = {0.7f, 0.8f}; tr.rotationDeg = 17;
    for (int m = 0; m <= static_cast<int>(BlendMode::HardLight); ++m) {
        Image cpu = ops::solid(97, 61, Color(0.3f, 0.5f, 0.2f, 1));
        auto gdst = dev->upload(cpu);
        auto gsrc = dev->upload(src);
        ops::composite(cpu, src, tr.matrix(), 0.8f, static_cast<BlendMode>(m));
        dev->composite(*gdst, *gsrc, tr.matrix(), 0.8f, static_cast<BlendMode>(m));
        float diff = ops::meanAbsDiff(cpu, dev->download(*gdst));
        if (diff > 1e-4f) std::printf("  blend %s diff %g\n", blendModeName(static_cast<BlendMode>(m)), diff);
        GCHECK(diff < 1e-4f);
    }
    // blur
    {
        auto g = dev->upload(src);
        auto gb = dev->gaussianBlur(*g, 7.5f);
        GCHECK(ops::meanAbsDiff(ops::gaussianBlur(src, 7.5f), dev->download(*gb)) < 1e-5f);
    }
    // color adjust
    {
        ColorAdjust a; a.exposure = 0.7f; a.contrast = 1.3f; a.saturation = 0.6f; a.gamma = 1.4f; a.tint = Color(1, 0.9f, 0.8f, 1);
        Image cpu = src;
        ops::colorAdjust(cpu, a);
        auto g = dev->upload(src);
        dev->colorAdjust(*g, a);
        GCHECK(ops::meanAbsDiff(cpu, dev->download(*g)) < 1e-4f);
    }
    // mix + fill
    {
        Image b = ops::solid(97, 61, Color(0, 0, 1, 1));
        auto ga = dev->upload(src), gb = dev->upload(b);
        auto gm = dev->mix(*ga, *gb, 0.3f);
        GCHECK(ops::meanAbsDiff(ops::mix(src, b, 0.3f), dev->download(*gm)) < 1e-6f);
        auto gf = dev->create(8, 8);
        dev->fill(*gf, Color(0.25f, 0.5f, 0.75f, 1));
        GCHECK(dev->download(*gf).pixel(7, 7) == Color(0.25f, 0.5f, 0.75f, 1));
    }
}
