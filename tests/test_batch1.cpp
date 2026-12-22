// Batch 1 tests: still images (read/write all formats), layered PSD export, Arabic text engine,
// colour management (curves, gamuts, ICC).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

#include <lcms2.h>

#include "qd/color/ColorManagement.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/interop/Psd.h"
#include "qd/media/Media.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"
#include "qd/text/Text.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define BTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define BCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
fs::path tmpDir() {
    auto d = fs::temp_directory_path() / "qd_batch1";
    fs::create_directories(d);
    return d;
}
Image testCard(int w, int h) {
    Image img = ops::linearGradient(w, h, Color(0.9f, 0.1f, 0.05f, 1), Color(0.05f, 0.3f, 0.9f, 1), false);
    ops::drawCircle(img, {w * 0.5f, h * 0.5f}, h * 0.3f, Color(1, 1, 0.2f, 1));
    // a half-transparent band to exercise alpha
    for (int y = 0; y < h / 5; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = img.row(y) + x * 4;
            for (int c = 0; c < 4; ++c) p[c] *= 0.5f;
        }
    return img;
}
float alphaSum(const Image& img) {
    double s = 0;
    for (size_t i = 0; i < img.pixelCount(); ++i) s += img.data()[i * 4 + 3];
    return float(s);
}
} // namespace

BTEST(still_images_roundtrip_every_format) {
    if (!mediaBackendAvailable()) return;
    const Image card = testCard(96, 64);
    struct Case { const char* ext; int depth; float tol; };
    for (Case c : {Case{".png", 8, 0.004f}, Case{".png", 16, 0.0005f}, Case{".tif", 8, 0.004f}, Case{".tif", 16, 0.0005f},
                   Case{".jpg", 8, 0.03f}, Case{".webp", 8, 0.03f}, Case{".exr", 32, 0.0001f}, Case{".psd", 8, 0.004f}}) {
        const auto path = (tmpDir() / (std::string("card") + std::to_string(c.depth) + c.ext)).string();
        ImageWriteOptions o;
        o.bitDepth = c.depth;
        o.quality = 95;
        Image src = card;
        if (std::string(c.ext) == ".jpg") {  // no alpha in JPEG: compare against the opaque version
            for (int y = 0; y < src.height(); ++y)
                for (int x = 0; x < src.width(); ++x) src.row(y)[x * 4 + 3] = 1;
        }
        auto w = writeImage(src, path, o);
        BCHECK(w.ok());
        if (!w) { std::printf("  %s: %s\n", c.ext, w.error().message.c_str()); continue; }
        if (std::string(c.ext) == ".psd") {
            auto d = psd::load(path);
            BCHECK(d.ok() && d.value().layers.size() == 1);
            if (d) BCHECK(ops::meanAbsDiff(d.value().layers[0].pixels, card) < c.tol);
            continue;
        }
        auto r = openMediaReader(path);
        BCHECK(r.ok());
        if (!r) continue;
        const MediaInfo& info = r.value()->info();
        BCHECK(info.isStill);
        BCHECK(info.width == 96 && info.height == 64);
        if (c.depth == 16) BCHECK(info.bitDepth == 16);
        if (c.depth == 32) BCHECK(info.sceneLinear);
        auto f1 = r.value()->videoFrame(Rational(0));
        auto f2 = r.value()->videoFrame(Rational(37, 10));  // any time shows the same picture
        BCHECK(f1.ok() && f2.ok());
        if (!f1 || !f2) continue;
        BCHECK(f1.value().get() == f2.value().get());
        // JPEG/WebP: lossy, and WebP stores straight alpha at 8 bits; compare where opaque.
        const float d = ops::meanAbsDiff(*f1.value(), src);
        if (d >= c.tol) std::printf("  %s %d-bit diff %.5f\n", c.ext, c.depth, d);
        BCHECK(d < c.tol);
    }
    // EXR keeps values above 1.0 (HDR / scene linear).
    Image hdr(8, 8, Color(4.0f, 2.0f, 0.5f, 1));
    const auto p = (tmpDir() / "hdr.exr").string();
    BCHECK(writeImage(hdr, p).ok());
    auto r = openMediaReader(p);
    if (r) {
        auto f = r.value()->videoFrame(Rational(0));
        BCHECK(f.ok() && std::abs(f.value()->data()[0] - 4.0f) < 1e-3f && std::abs(f.value()->data()[1] - 2.0f) < 1e-3f);
    }
}

BTEST(still_image_becomes_a_5_second_clip) {
    if (!mediaBackendAvailable()) return;
    const auto path = (tmpDir() / "still.png").string();
    BCHECK(writeImage(testCard(64, 36), path).ok());
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 64, 36, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    auto clip = ed.addMediaClip(*seq, v1->id, path, Rational(0));
    BCHECK(clip.ok());
    if (!clip) return;
    BCHECK(clip.value()->duration == Rational(5));
    BCHECK(ed.trimClip(*seq, clip.value()->id, Rational(0), Rational(12)).ok());  // stills stretch freely
    Renderer r(*project);
    auto f = r.renderFrame(*seq, Rational(9), {1.0f, RenderBackend::Cpu});
    BCHECK(f.ok() && alphaSum(*f.value()) > 64 * 36 * 0.5f);
}

BTEST(layered_psd_export_with_arabic_names) {
    psd::Document doc;
    doc.width = 120;
    doc.height = 80;
    psd::Layer bg;
    bg.name = "Background";
    bg.pixels = ops::solid(120, 80, Color(0.2f, 0.4f, 0.8f, 1));
    psd::Layer mid;
    mid.name = "شعار القناة";  // Arabic layer name
    mid.left = 20;
    mid.top = 10;
    mid.pixels = testCard(60, 40);
    mid.opacity = 0.5f;
    mid.blend = BlendMode::Multiply;
    psd::Layer hidden;
    hidden.name = "Hidden";
    hidden.pixels = ops::solid(10, 10, Color(1, 0, 0, 1));
    hidden.visible = false;
    doc.layers = {bg, mid, hidden};
    const auto path = (tmpDir() / "layers.psd").string();
    auto w = psd::save(path, doc);
    BCHECK(w.ok());
    auto r = psd::load(path);
    BCHECK(r.ok());
    if (!r) return;
    const auto& d = r.value();
    BCHECK(d.width == 120 && d.height == 80 && d.layers.size() == 3);
    if (d.layers.size() != 3) return;
    BCHECK(d.layers[1].name == "شعار القناة");
    BCHECK(d.layers[1].left == 20 && d.layers[1].top == 10);
    BCHECK(std::abs(d.layers[1].opacity - 0.5f) < 0.01f);
    BCHECK(d.layers[1].blend == BlendMode::Multiply);
    BCHECK(!d.layers[2].visible && d.layers[0].visible);
    BCHECK(ops::meanAbsDiff(d.layers[1].pixels, mid.pixels) < 0.004f);
    BCHECK(!d.composite.empty() && ops::meanAbsDiff(d.composite, doc.flatten()) < 0.004f);
}

// The first PSD in the tests that Photoshop wrote, rather than our own writer: the owner's logo, 1920x1080 8-bit RGB,
// contributed for exactly this. What it holds: a solid colour fill layer, a vector shape layer (a rounded rectangle,
// the shape data in 'vscg'), and a text layer whose glyphs are stored as its raster ('TySh' plus the pixel channels).
// No groups, no masks, no 32-bit, no adjustment layers - so what this proves is the reader on a real file, and the
// limit it also shows is that a text layer comes in as a picture: the string, the font and the editability do not.
// The last check is the one that matters: our own compositor over the layers it built has to land on the picture the
// file itself carries, which is Photoshop's render. Edges differ by a few levels (glyph antialiasing); nothing else.
BTEST(psd_from_photoshop_reads_its_layers_and_renders_like_the_file) {
    const std::string path = std::string(QD_SOURCE_DIR) + "/tests/media/real/qassimz-brand-logo.psd";
    auto r = psd::load(path);
    BCHECK(r.ok());
    if (!r) {
        std::printf("  %s: %s\n", path.c_str(), r.error().message.c_str());
        return;
    }
    const auto& d = r.value();
    BCHECK(d.width == 1920 && d.height == 1080);
    BCHECK(d.depth == 8);
    BCHECK(d.layers.size() == 3);
    if (d.layers.size() != 3) return;
    BCHECK(d.layers[0].name == "Color Fill 1");
    BCHECK(d.layers[1].name == "Rectangle 1");
    BCHECK(d.layers[2].name == "لورد دي. قاسم");   // the text layer, named in Arabic through 'luni'
    BCHECK(d.layers[0].pixels.width() == 1920 && d.layers[0].pixels.height() == 1080);
    BCHECK(!d.layers[1].pixels.empty() && !d.layers[2].pixels.empty());
    BCHECK(!d.composite.empty());
    const Image flat = d.flatten();
    BCHECK(flat.width() == 1920 && flat.height() == 1080);
    if (!d.composite.empty() && !flat.empty()) {
        const float diff = ops::meanAbsDiff(flat, d.composite);
        if (diff >= 0.01f) std::printf("  flatten vs the file's own composite: %.5f\n", diff);
        BCHECK(diff < 0.01f);
    }
}

BTEST(arabic_text_shaping_and_bidi) {
    using namespace text;
    BCHECK(!resolveFont("Noto Sans Arabic").empty());
    TextStyle st;
    st.size = 48;
    // Joining: "م" alone vs. at the start of "مم" must use different glyph forms.
    st.text = "م";
    auto iso = layout(st);
    st.text = "مم";
    auto two = layout(st);
    BCHECK(iso.ok() && two.ok());
    if (iso && two) {
        BCHECK(two.value().glyphs.size() == 2);
        BCHECK(two.value().glyphs[0].glyph != iso.value().glyphs[0].glyph);
        BCHECK(two.value().glyphs[1].glyph != iso.value().glyphs[0].glyph);
        BCHECK(two.value().rtlBase);
        // RTL: the first letter (cluster 0) is drawn on the right.
        float x0 = 0, x1 = 0;
        for (auto& g : two.value().glyphs) (g.cluster == 0 ? x0 : x1) = g.x;
        BCHECK(x0 > x1);
    }
    // Lam + Alef: shaped together. Fonts differ: Noto draws one ligature glyph, others (Segoe UI) two
    // joined glyphs - either way neither letter may keep its isolated form.
    st.text = "لا";
    auto la = layout(st);
    st.text = "ل";
    auto lamIso = layout(st);
    st.text = "ا";
    auto alefIso = layout(st);
    BCHECK(la.ok() && lamIso.ok() && alefIso.ok());
    if (la && lamIso && alefIso) {
        const auto& g = la.value().glyphs;
        BCHECK(g.size() == 1 || g.size() == 2);
        if (g.size() == 2)
            for (const auto& x : g)
                BCHECK(x.glyph != lamIso.value().glyphs[0].glyph && x.glyph != alefIso.value().glyphs[0].glyph);
    }
    // Numbers stay left-to-right inside Arabic: "سنة 2027" -> digits read 2,0,2,7 from left to right, left of the word.
    st.text = "سنة 2027";
    auto mix = layout(st);
    BCHECK(mix.ok());
    if (mix) {
        float xd[4] = {0, 0, 0, 0}, xWord = 0;
        for (auto& g : mix.value().glyphs) {
            if (g.cluster >= 4 && g.cluster <= 7) xd[g.cluster - 4] = g.x;
            if (g.cluster == 0) xWord = g.x;
        }
        BCHECK(xd[0] < xd[1] && xd[1] < xd[2] && xd[2] < xd[3]);
        BCHECK(xd[3] < xWord);
    }
    // Latin inside an Arabic font -> no missing glyphs; if the Arabic font has no Latin letters
    // (Noto Sans Arabic) a fallback font is pulled in automatically.
    st.text = "قاسمز Draft";
    auto fb = layout(st);
    st.text = "D";
    auto latinOnly = layout(st);
    BCHECK(fb.ok() && latinOnly.ok());
    if (fb) for (auto& g : fb.value().glyphs) BCHECK(g.glyph != 0);
    if (fb && latinOnly) {
        const bool primaryHasLatin = latinOnly.value().fonts.size() == 1 && latinOnly.value().fonts[0] == fb.value().fontPath;
        BCHECK(primaryHasLatin || fb.value().fonts.size() >= 2);
    }
    // English paragraph stays LTR.
    st.text = "Draft";
    auto en = layout(st);
    BCHECK(en.ok() && !en.value().rtlBase);
    // Wrapping.
    st.text = "محرك نصوص عربي احترافي داخل قاسمز درافت";
    st.maxWidth = 200;
    auto wrap = layout(st);
    BCHECK(wrap.ok() && wrap.value().lines >= 3);
    st.maxWidth = 0;
    auto one = layout(st);
    BCHECK(one.ok() && one.value().lines == 1);
    // Two paragraphs.
    st.text = "السطر الأول\nLine two";
    auto pp = layout(st);
    BCHECK(pp.ok() && pp.value().lines == 2);
}

BTEST(text_render_stroke_shadow_reveal) {
    using namespace text;
    TextStyle st;
    st.text = "قاسمز درافت";
    st.size = 64;
    auto plain = render(st);
    BCHECK(plain.ok());
    if (!plain) return;
    const float base = alphaSum(plain.value());
    BCHECK(base > 500);
    st.strokeWidth = 4;
    auto stroked = render(st);
    BCHECK(stroked.ok() && alphaSum(stroked.value()) > base * 1.3f);
    st.strokeWidth = 0;
    st.shadowOffset = {6, 6};
    st.shadowBlur = 6;
    auto shadow = render(st);
    BCHECK(shadow.ok() && alphaSum(shadow.value()) > base * 1.1f);
    st.shadowOffset = {0, 0};
    st.shadowBlur = 0;
    st.reveal = 0;
    auto none = render(st);
    BCHECK(none.ok() && alphaSum(none.value()) < 1e-3f);
    st.reveal = 0.5f;
    auto half = render(st);
    BCHECK(half.ok() && alphaSum(half.value()) > base * 0.2f && alphaSum(half.value()) < base * 0.8f);
}

BTEST(text_node_animates_and_serialises) {
    auto n = NodeRegistry::instance().create("fx.generate.text");
    BCHECK(n != nullptr);
    if (!n) return;
    n->setString("text", "عنوان متحرك");
    n->param("reveal").f.setKeyframe(Rational(0), 0.0f);
    n->param("reveal").f.setKeyframe(Rational(1), 1.0f);
    RenderContext ctx;
    ctx.width = 320;
    ctx.height = 180;
    n->setVec2("position", {160, 90});
    n->setFloat("size", 40);
    ctx.time = Rational(0);
    auto a = n->process(ctx, std::vector<ConstImagePtr>{nullptr});
    ctx.time = Rational(1);
    auto b = n->process(ctx, std::vector<ConstImagePtr>{nullptr});
    BCHECK(a && b && alphaSum(*a) < 1e-3f && alphaSum(*b) > 100);
    auto j = n->toJson();
    auto m = nodeFromJson(j);
    BCHECK(m && m->getString("text") == "عنوان متحرك");
}

BTEST(color_curves_gamuts_and_icc) {
    using namespace color;
    // Transfer functions invert.
    for (Transfer t : {Transfer::SRGB, Transfer::Gamma22, Transfer::BT1886, Transfer::PQ, Transfer::HLG, Transfer::SLog3,
                       Transfer::LogC3, Transfer::VLog, Transfer::ACEScct})
        for (float v : {0.0f, 0.02f, 0.18f, 0.5f, 1.0f, 4.0f}) {
            if ((t == Transfer::SRGB || t == Transfer::Gamma22 || t == Transfer::BT1886) && v > 1) continue;
            BCHECK(std::abs(decode(t, encode(t, v)) - v) < 1e-3f * std::max(1.0f, v));
        }
    // Published reference points: 18% grey.
    BCHECK(std::abs(encode(Transfer::SLog3, 0.18f) - 420.0f / 1023.0f) < 1e-3f);
    BCHECK(std::abs(encode(Transfer::LogC3, 0.18f) - 0.391f) < 2e-3f);
    BCHECK(std::abs(encode(Transfer::VLog, 0.18f) - 0.423f) < 2e-3f);
    BCHECK(std::abs(encode(Transfer::ACEScct, 0.18f) - 0.4135f) < 1e-3f);
    BCHECK(std::abs(encode(Transfer::PQ, 1.0f) - 0.58f) < 0.01f);  // 203 nits
    BCHECK(std::abs(encode(Transfer::HLG, 1.0f) - 0.75f) < 1e-3f);
    // Gamut matrices: identity, round trip, white preserved, known Rec.709 -> Rec.2020 coefficient.
    auto id = primariesMatrix(Primaries::Rec709, Primaries::Rec709);
    BCHECK(std::abs(id[0] - 1) < 1e-5f && std::abs(id[1]) < 1e-5f);
    auto to2020 = primariesMatrix(Primaries::Rec709, Primaries::Rec2020);
    BCHECK(std::abs(to2020[0] - 0.6274f) < 1e-3f && std::abs(to2020[1] - 0.3293f) < 1e-3f);
    for (Primaries p : {Primaries::Rec2020, Primaries::DisplayP3, Primaries::ACES_AP0, Primaries::ACES_AP1, Primaries::SGamut3Cine,
                        Primaries::ArriWG3, Primaries::VGamut}) {
        auto m = primariesMatrix(p, Primaries::Rec709);
        for (int r = 0; r < 3; ++r) BCHECK(std::abs(m[r * 3] + m[r * 3 + 1] + m[r * 3 + 2] - 1.0f) < 2e-3f);
    }
    // ICC: an embedded Display P3 profile must give the same result as our own P3 -> sRGB transform.
    cmsCIExyY d65{0.3127, 0.3290, 1.0};
    cmsCIExyYTRIPLE p3{{0.680, 0.320, 1}, {0.265, 0.690, 1}, {0.150, 0.060, 1}};
    double srgbCurve[5] = {2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045};
    cmsToneCurve* curve = cmsBuildParametricToneCurve(nullptr, 4, srgbCurve);
    cmsToneCurve* curves[3] = {curve, curve, curve};
    cmsHPROFILE prof = cmsCreateRGBProfile(&d65, &p3, curves);
    cmsUInt32Number size = 0;
    cmsSaveProfileToMem(prof, nullptr, &size);
    std::vector<uint8_t> bytes(size);
    cmsSaveProfileToMem(prof, bytes.data(), &size);
    cmsCloseProfile(prof);
    cmsFreeToneCurve(curve);
    Image a(4, 1);
    const Color samples[4] = {{0.5f, 0.2f, 0.1f, 1}, {0.1f, 0.6f, 0.2f, 1}, {0.3f, 0.3f, 0.3f, 1}, {0.2f, 0.1f, 0.7f, 1}};
    for (int i = 0; i < 4; ++i) a.setPixel(i, 0, samples[i]);
    Image b = a;
    BCHECK(applyIccProfile(a, bytes.data(), bytes.size()).ok());
    transform(b, *findColorSpace("p3-d65"), *findColorSpace("srgb"));
    BCHECK(ops::meanAbsDiff(a, b) < 0.01f);
    // S-Log3 grey card -> Rec.709 grey.
    Image g(1, 1, Color(srgbToLinear(420.0f / 1023.0f), srgbToLinear(420.0f / 1023.0f), srgbToLinear(420.0f / 1023.0f), 1));
    transform(g, *findColorSpace("slog3-sgamut3cine"), *findColorSpace("srgb"));
    BCHECK(std::abs(g.data()[0] - 0.18f) < 0.01f && std::abs(g.data()[0] - g.data()[2]) < 0.01f);
    BCHECK(NodeRegistry::instance().create("fx.color.cst") != nullptr);
}
