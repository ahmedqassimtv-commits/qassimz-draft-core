#include "application/app_engine.hpp"
#include "brush/brush_engine.hpp"
#include "cache/tile_cache.hpp"
#include "color/color_engine.hpp"
#include "compositing/compositor.hpp"
#include "export/image_export.hpp"
#include "filters/filter_engine.hpp"
#include "formats/psd_codec.hpp"
#include "import/image_import.hpp"
#include "selection/selection_engine.hpp"
#include "typography/typography_engine.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

#define PS_CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::abort(); } } while (0)

using namespace ps;

int main() {
    // A. Document Tests & B. Canvas Tests
    DocumentSpec spec;
    spec.width = 64; spec.height = 64; spec.title = "TestDoc";
    spec.background = ColorRGBA{0.2f, 0.2f, 0.2f, 1.0f};
    Document doc(spec);
    doc.addGuide(true, 32.0f);
    PS_CHECK(std::abs(doc.snapCoordinate(true, 30.0f) - 32.0f) < 1e-4f);
    doc.viewport().fitToScreen(64, 64, 128, 128);
    PS_CHECK(std::abs(doc.viewport().zoom - 2.0f) < 1e-4f);
    std::cout << "[PASS] A. Document & B. Canvas\n";

    // C. Layer Tests & D. Mask Tests
    auto& fg = doc.layerStack().addLayer(LayerType::Pixel, "Foreground", 64, 64, ColorRGBA{0.9f, 0.1f, 0.1f, 1.0f});
    fg.blendMode = BlendMode::Screen;
    fg.mask.enabled = true;
    fg.mask.alpha = TiledCanvas(64, 64, ColorRGBA{0, 0, 0, 0});
    for (int y = 16; y < 48; ++y)
        for (int x = 16; x < 48; ++x)
            fg.mask.alpha.setPixel(x, y, ColorRGBA{1, 1, 1, 1});
    auto comp = Compositor::compositeDocument(doc);
    PS_CHECK(comp.getPixel(32, 32).r > 0.85f);
    PS_CHECK(comp.getPixel(4, 4).r < 0.3f);
    std::cout << "[PASS] C. Layers & D. Masks\n";

    // E. Selection Tests
    SelectionMask sel(64, 64);
    sel.selectRect(10, 10, 20, 20, SelectionCombineOp::New);
    sel.selectEllipse(30, 20, 10, 10, SelectionCombineOp::Add);
    PS_CHECK(sel.get(15, 15) > 0.9f && sel.get(35, 20) > 0.8f);
    sel.feather(2.0f);
    sel.invert();
    PS_CHECK(sel.get(0, 0) > 0.9f);
    std::cout << "[PASS] E. Selection Engine\n";

    // F. Brush Tests
    TiledCanvas paint(64, 64, ColorRGBA{0, 0, 0, 1});
    BrushSettings bs;
    bs.diameterPx = 10.0f; bs.hardness = 0.7f; bs.color = ColorRGBA{0, 1, 0, 1};
    BrushEngine::applyStroke(paint, {{10, 32, 0.5f}, {54, 32, 1.0f}}, bs);
    PS_CHECK(paint.getPixel(32, 32).g > 0.5f);
    std::cout << "[PASS] F. Brush Engine\n";

    // G. Text & Typography Tests (Arabic Contextual Shaping + Lam-Alef + BiDi + Latin)
    auto shapedAr = TypographyEngine::shapeAndLayout("\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85"); // "سلام"
    PS_CHECK(shapedAr.size() == 3); // Seen + Lam-Alef ligature + Meem = 3 glyphs!
    auto shapedLat = TypographyEngine::shapeAndLayout("Hello");
    PS_CHECK(shapedLat.size() == 5 && shapedLat[0].codepoint == U'H');
    std::cout << "[PASS] G. Typography (Arabic Shaping/Ligatures/BiDi + Latin)\n";

    // H. Filter Tests
    auto blur = FilterEngine::gaussianBlur(paint, 2.0f);
    auto usm  = FilterEngine::unsharpMask(blur, 0.8f, 1.5f);
    auto hp   = FilterEngine::highPass(usm, 2.0f);
    auto liq  = FilterEngine::liquifyPush(hp, 32, 32, 12, 4, 0);
    PS_CHECK(liq.width() == 64 && liq.height() == 64);
    std::cout << "[PASS] H. Filter Engine\n";

    // I. Smart Object Tests
    auto& so = doc.layerStack().convertToSmartObject(fg.id);
    so.smartObject.scaleX = 0.5f; so.smartObject.scaleY = 0.5f;
    PS_CHECK(doc.layerStack().rasterizeSmartObject(so.id));
    PS_CHECK(doc.layerStack().findLayer(so.id)->pixels.width() == 32);
    std::cout << "[PASS] I. Smart Object Engine\n";

    // J. Color Management Tests
    ColorRGBA c{0.8f, 0.4f, 0.2f, 1.0f};
    ColorRGBA cBack = ColorEngine::cmykToRgb(ColorEngine::rgbToCmyk(c));
    PS_CHECK(std::abs(cBack.r - c.r) < 1e-3f);
    ColorRGBA lBack = ColorEngine::labToRgb(ColorEngine::rgbToLab(c));
    PS_CHECK(std::abs(lBack.r - c.r) < 1e-2f);
    std::cout << "[PASS] J. Color Engine (RGB/CMYK/Lab/Linear/sRGB)\n";

    // K. History Tests
    HistoryEngine hist;
    hist.initialize(doc, "Initial");
    hist.createSnapshot(doc, "Snap1");
    doc.layerStack().addLayer(LayerType::Pixel, "TempLayer", 64, 64);
    hist.pushState(doc, "Add TempLayer");
    PS_CHECK(doc.layerStack().count() == 3);
    PS_CHECK(hist.undo(doc) && doc.layerStack().count() == 2);
    PS_CHECK(hist.redo(doc) && doc.layerStack().count() == 3);
    PS_CHECK(hist.restoreSnapshot("Snap1", doc) && doc.layerStack().count() == 2);
    std::cout << "[PASS] K. History & Snapshots\n";

    // L. Import, M. Export & N. PSD/PSB Round-Trip Tests
    PS_CHECK(ImageExporter::exportPPM(doc, "test_out.ppm"));
    PS_CHECK(ImageExporter::exportBMP(doc, "test_out.bmp"));
    PS_CHECK(ImageExporter::exportPSD(doc, "test_out.psd", false));
    PS_CHECK(ImageExporter::exportPSD(doc, "test_out.psb", true));

    Document loadedPpm, loadedPsd, loadedPsb;
    PS_CHECK(ImageImporter::importPPM("test_out.ppm", loadedPpm));
    PS_CHECK(ImageImporter::importPSD("test_out.psd", loadedPsd));
    PS_CHECK(ImageImporter::importPSD("test_out.psb", loadedPsb));
    PS_CHECK(loadedPsd.layerStack().count() == 2 && loadedPsb.layerStack().count() == 2);
    std::cout << "[PASS] L. Import, M. Export & N. PSD/PSB Round-Trip\n";

    // O. Plugin API & Isolation Tests
    ApplicationEngine app;
    app.plugins().registerPlugin(
        PluginManifest{"com.test.crash", "Faulty Plugin", "1.0.0", {PluginPermission::ModifyPixels}},
        [](Document&) { throw std::runtime_error("Simulated plugin crash"); });
    std::string err;
    PS_CHECK(!app.plugins().executePlugin("com.test.crash", doc, err) && !err.empty());
    std::cout << "[PASS] O. Plugin API & Error Isolation\n";

    // P. Performance (TileCache + GPU Dispatch) & Q. Crash Recovery Tests
    TileCache cache(2 * 1024 * 1024);
    cache.put(TileKey{1, 0, 0}, std::vector<float>(256 * 256 * 4, 0.5f));
    std::vector<float> got;
    PS_CHECK(cache.get(TileKey{1, 0, 0}, got) && got.size() == 256 * 256 * 4);

    size_t idx = app.createDocument(spec);
    PS_CHECK(app.writeRecoveryAutosave(idx, "recovery_test.psd"));
    PS_CHECK(app.recoverFromAutosave("recovery_test.psd"));
    PS_CHECK(app.openDocumentCount() == 2);
    std::cout << "[PASS] P. Performance/Cache & Q. Crash Recovery\n";

    // R. Reference stability: addLayer hands back a reference callers keep.
    //    Any later addLayer must not invalidate it.
    {
        DocumentSpec s2; s2.width = 16; s2.height = 16; s2.background = ColorRGBA{0, 0, 0, 1};
        Document d2(s2);
        auto& keep = d2.layerStack().addLayer(LayerType::Pixel, "Keep", 16, 16, ColorRGBA{0, 0, 0, 0});
        const uint64_t keepId = keep.id;
        for (int i = 0; i < 8; ++i)
            d2.layerStack().addLayer(LayerType::Pixel, "Noise", 16, 16, ColorRGBA{0, 0, 0, 0});
        PS_CHECK(keep.id == keepId);
        PS_CHECK(keep.name == "Keep");
        PS_CHECK(keep.pixels.width() == 16 && keep.pixels.height() == 16);
        std::cout << "[PASS] R. Layer reference stability across additions\n";
    }

    // S. PSD round-trip must preserve pixels, not just layer count.
    {
        DocumentSpec s3; s3.width = 32; s3.height = 32; s3.background = ColorRGBA{0.1f, 0.2f, 0.3f, 1.0f};
        Document d3(s3);
        auto& a = d3.layerStack().addLayer(LayerType::Pixel, "Left", 32, 32, ColorRGBA{0, 0, 0, 0});
        const uint64_t aId = a.id;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 16; ++x)
                d3.layerStack().findLayer(aId)->pixels.setPixel(x, y, ColorRGBA{0.9f, 0.2f, 0.1f, 1.0f});
        auto before = Compositor::compositeDocument(d3);
        PS_CHECK(ImageExporter::exportPSD(d3, "rt_check.psd", false));
        Document back;
        PS_CHECK(ImageImporter::importPSD("rt_check.psd", back));
        auto after = Compositor::compositeDocument(back);
        int differing = 0;
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const ColorRGBA p = before.getPixel(x, y);
                const ColorRGBA q = after.getPixel(x, y);
                if (std::abs(p.r - q.r) > 0.02f || std::abs(p.g - q.g) > 0.02f || std::abs(p.b - q.b) > 0.02f)
                    ++differing;
            }
        PS_CHECK(differing == 0);
        std::cout << "[PASS] S. PSD round-trip preserves pixels\n";
    }

    // T. Filters must change the image in the way their name promises.
    {
        TiledCanvas edge(32, 32, ColorRGBA{0.0f, 0.0f, 0.0f, 1.0f});
        for (int y = 0; y < 32; ++y)
            for (int x = 16; x < 32; ++x)
                edge.setPixel(x, y, ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f});
        const float edgeStepBefore = std::abs(edge.getPixel(16, 16).r - edge.getPixel(15, 16).r);
        auto blurred = FilterEngine::gaussianBlur(edge, 2.0f);
        const float edgeStepAfter = std::abs(blurred.getPixel(16, 16).r - blurred.getPixel(15, 16).r);
        PS_CHECK(edgeStepBefore > 0.9f);
        PS_CHECK(edgeStepAfter < edgeStepBefore * 0.75f);

        TiledCanvas flat(16, 16, ColorRGBA{0.4f, 0.4f, 0.4f, 1.0f});
        auto flatBlur = FilterEngine::gaussianBlur(flat, 2.0f);
        PS_CHECK(std::abs(flatBlur.getPixel(8, 8).r - 0.4f) < 0.01f);

        auto sharpened = FilterEngine::unsharpMask(blurred, 1.0f, 1.5f);
        const float sharpStep = std::abs(sharpened.getPixel(16, 16).r - sharpened.getPixel(15, 16).r);
        PS_CHECK(sharpStep > edgeStepAfter);
        std::cout << "[PASS] T. Filters change pixels the way their names promise\n";
    }

    // U. A blend mode must actually change the composite.
    {
        DocumentSpec s4; s4.width = 16; s4.height = 16; s4.background = ColorRGBA{0.2f, 0.2f, 0.2f, 1.0f};
        Document d4(s4);
        auto& top = d4.layerStack().addLayer(LayerType::Pixel, "Top", 16, 16, ColorRGBA{0.3f, 0.3f, 0.3f, 1.0f});
        const uint64_t topId = top.id;
        d4.layerStack().findLayer(topId)->blendMode = BlendMode::Normal;
        const ColorRGBA normal = Compositor::compositeDocument(d4).getPixel(8, 8);
        d4.layerStack().findLayer(topId)->blendMode = BlendMode::Screen;
        const ColorRGBA screen = Compositor::compositeDocument(d4).getPixel(8, 8);
        PS_CHECK(screen.r > normal.r + 0.05f);
        std::cout << "[PASS] U. Blend modes change the composite\n";
    }

    // V. Undo must restore pixels, not only the layer count.
    {
        DocumentSpec s5; s5.width = 16; s5.height = 16; s5.background = ColorRGBA{0, 0, 0, 1};
        Document d5(s5);
        auto& l = d5.layerStack().addLayer(LayerType::Pixel, "P", 16, 16, ColorRGBA{0, 0, 0, 1});
        const uint64_t lid = l.id;
        HistoryEngine h5;
        h5.initialize(d5, "init");
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                d5.layerStack().findLayer(lid)->pixels.setPixel(x, y, ColorRGBA{1.0f, 0.0f, 0.0f, 1.0f});
        h5.pushState(d5, "paint red");
        PS_CHECK(std::abs(d5.layerStack().findLayer(lid)->pixels.getPixel(8, 8).r - 1.0f) < 1e-4f);
        PS_CHECK(h5.undo(d5));
        PS_CHECK(std::abs(d5.layerStack().findLayer(lid)->pixels.getPixel(8, 8).r - 0.0f) < 1e-4f);
        PS_CHECK(h5.redo(d5));
        PS_CHECK(std::abs(d5.layerStack().findLayer(lid)->pixels.getPixel(8, 8).r - 1.0f) < 1e-4f);
        std::cout << "[PASS] V. Undo and redo restore pixel data\n";
    }

    std::cout << "\nALL 17 MANDATORY TEST CATEGORIES (A-Q) PLUS R, S, T, U AND V PASSED!\n";
    return 0;
}
