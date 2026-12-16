// Adobe After Effects effect plugins through qd-aex-host.exe (the owner's personal-use experiment). On a Windows
// build with the After Effects SDK unpacked, the SDK's own Skeleton sample is built as a real .aex and run through
// the host; elsewhere only the platform check runs.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#include "qd/graph/Node.h"
#include "qd/plugins/Aex.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define XTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define XCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

#ifndef _WIN32
XTEST(adobe_effects_are_windows_only) {
    auto r = plugins::scanAdobe("/tmp");
    XCHECK(!r.ok() && r.error().message.find("Windows only") != std::string::npos);
}
#endif

#if defined(QD_TEST_AEX_HOST) && defined(QD_TEST_AEX_DIR)
namespace {
ImagePtr renderNode(Node& n, const Image& in, int maxGrow = 0) {
    RenderContext ctx;
    ctx.maxGrow = maxGrow;
    ctx.width = in.width();
    ctx.height = in.height();
    ctx.rate = FrameRate{Rational(25)};
    const ConstImagePtr input = std::make_shared<const Image>(in);
    return n.process(ctx, std::span<const ConstImagePtr>(&input, 1));
}
} // namespace

XTEST(adobe_skeleton_sample_runs_in_its_own_host) {
    auto scanned = plugins::scanAdobe(QD_TEST_AEX_DIR, QD_TEST_AEX_HOST);
    if (!scanned) std::printf("  scan: %s\n", scanned.error().message.c_str());
    XCHECK(scanned.ok());
    const auto all = plugins::adobeEffects();
    const plugins::AdobeEffectInfo* sk = nullptr;
    for (const auto& e : all)
        if (e.path.find("Skeleton") != std::string::npos) sk = &e;
    XCHECK(sk != nullptr);
    if (!sk) return;
    if (!sk->error.empty()) std::printf("  Skeleton: %s\n", sk->error.c_str());
    for (const auto& m : sk->missingSuites) std::printf("  asked for and not provided: %s\n", m.c_str());
    XCHECK(sk->error.empty() && !sk->nodeType.empty() && sk->deep);
    XCHECK(sk->parameters.size() == 2);
    NodePtr n = NodeRegistry::instance().create(sk->nodeType);
    XCHECK(n != nullptr);
    if (!n) return;

    // Skeleton renders the classic way (no SmartFX) at 16 bits: it adds (A_u_char)(gain * 32768 / 100) to each colour channel: gain 0.5 -> +163 of 32768.
    const float enc = 16384.0f / 32768.0f;
    Image in(16, 8, Color(srgbToLinear(enc), srgbToLinear(enc), srgbToLinear(enc), 1.0f));
    n->setFloat("p1", 0.0f);
    ImagePtr same = renderNode(*n, in);
    XCHECK(same && std::fabs(same->pixel(3, 3).r - in.pixel(3, 3).r) < 1e-4f);
    n->setFloat("p1", 0.5f);
    ImagePtr out = renderNode(*n, in);
    XCHECK(out != nullptr);
    if (!out) return;
    const float expect = srgbToLinear((16384.0f + 163.0f) / 32768.0f);
    const Color c = out->pixel(7, 4);
    if (std::fabs(c.g - expect) > 1e-4f) std::printf("  got %f expected %f\n", c.g, expect);
    XCHECK(std::fabs(c.r - expect) < 1e-4f && std::fabs(c.g - expect) < 1e-4f && std::fabs(c.b - expect) < 1e-4f);
    XCHECK(std::fabs(c.a - 1.0f) < 1e-4f);
}

XTEST(adobe_smartfx_float_sample_runs_in_its_own_host) {
    auto scanned = plugins::scanAdobe(QD_TEST_AEX_DIR, QD_TEST_AEX_HOST);
    XCHECK(scanned.ok());
    const auto all = plugins::adobeEffects();
    const plugins::AdobeEffectInfo* nz = nullptr;
    for (const auto& e : all)
        if (e.path.find("SDK_Noise") != std::string::npos) nz = &e;
    XCHECK(nz != nullptr);
    if (!nz) return;
    if (!nz->error.empty()) std::printf("  SDK_Noise: %s\n", nz->error.c_str());
    for (const auto& m : nz->missingSuites) std::printf("  asked for and not provided: %s\n", m.c_str());
    XCHECK(nz->error.empty() && nz->smartRender && nz->floatColor && nz->parameters.size() == 1);
    NodePtr n = NodeRegistry::instance().create(nz->nodeType);
    XCHECK(n != nullptr);
    if (!n) return;
    // Values above white and fine steps: a 32-bit float effect keeps both.
    Image in(24, 12);
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 24; ++x) in.setPixel(x, y, Color(0.001f * x, 0.37f, 2.5f, 1.0f));
    n->setFloat("p1", 0.0f);  // no noise: SmartFX, float in, float out, the picture unchanged
    ImagePtr same = renderNode(*n, in);
    XCHECK(same != nullptr);
    if (!same) return;
    float worst = 0;
    for (int x = 0; x < 24; ++x) {
        const Color a = in.pixel(x, 5), b = same->pixel(x, 5);
        worst = std::max({worst, std::fabs(a.r - b.r), std::fabs(a.g - b.g), std::fabs(a.b - b.b) / 2.5f});
    }
    if (worst > 1e-4f) std::printf("  float round trip: worst %g\n", worst);
    XCHECK(worst <= 1e-4f);
    n->setFloat("p1", 100.0f);  // full noise: the picture changes, alpha does not
    ImagePtr noisy = renderNode(*n, in);
    XCHECK(noisy != nullptr);
    if (!noisy) return;
    float moved = 0;
    for (int x = 0; x < 24; ++x) moved += std::fabs(noisy->pixel(x, 6).g - in.pixel(x, 6).g);
    XCHECK(moved / 24 > 0.02f);
    XCHECK(std::fabs(noisy->pixel(3, 3).a - 1.0f) < 1e-5f);
}

XTEST(adobe_effect_draws_past_the_frame) {
    auto scanned = plugins::scanAdobe(QD_TEST_AEX_DIR, QD_TEST_AEX_HOST);
    XCHECK(scanned.ok());
    const plugins::AdobeEffectInfo* rs = nullptr;
    const auto all = plugins::adobeEffects();
    for (const auto& e : all)
        if (e.path.find("Resizer") != std::string::npos) rs = &e;
    XCHECK(rs != nullptr);
    if (!rs) return;
    if (!rs->error.empty()) std::printf("  Resizer: %s\n", rs->error.c_str());
    for (const auto& m : rs->missingSuites) std::printf("  asked for and not provided: %s\n", m.c_str());
    XCHECK(rs->error.empty());
    NodePtr n = NodeRegistry::instance().create(rs->nodeType);
    XCHECK(n != nullptr);
    if (!n) return;
    Image in(16, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) in.setPixel(x, y, Color(0.02f * x, 0.05f * y, 0.3f, 1.0f));
    n->setFloat("p1", 10.0f);  // a 10-pixel border on every side, in the effect's colour (128, 255, 255)

    ImagePtr kept = renderNode(*n, in);  // no room past the frame: the frame alone, the picture unchanged
    XCHECK(kept && kept->width() == 16 && kept->height() == 8);
    if (kept) XCHECK(std::fabs(kept->pixel(5, 3).r - in.pixel(5, 3).r) < 2e-3f);

    ImagePtr grown = renderNode(*n, in, 20);  // room for all of it: 36 x 28, the frame in the middle
    XCHECK(grown && grown->width() == 36 && grown->height() == 28);
    if (grown && grown->width() == 36) {
        const Color c = grown->pixel(15, 13), want = in.pixel(5, 3);
        if (std::fabs(c.r - want.r) > 2e-3f) std::printf("  centre %f %f %f, expected %f\n", c.r, c.g, c.b, want.r);
        XCHECK(std::fabs(c.r - want.r) < 2e-3f && std::fabs(c.g - want.g) < 2e-3f && std::fabs(c.b - want.b) < 2e-3f);
        const Color b = grown->pixel(2, 2);
        if (std::fabs(b.r - srgbToLinear(128.0f / 255.0f)) > 3e-3f) std::printf("  border %f %f %f %f\n", b.r, b.g, b.b, b.a);
        XCHECK(std::fabs(b.r - srgbToLinear(128.0f / 255.0f)) < 3e-3f && b.g > 0.99f && b.b > 0.99f && b.a > 0.99f);
    }

    ImagePtr clipped = renderNode(*n, in, 4);  // only 4 pixels of room: the border is cut to 4
    XCHECK(clipped && clipped->width() == 24 && clipped->height() == 16);
}
#endif
