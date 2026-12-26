// What Photoshop makes of layers, as measured on documents it saved with its own picture in them (tools/fotodraft/match.py
// holds the engine against hundreds of those; they are other people's files, so what they taught is written down here).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "qd/photo/Commands.h"
#include "qd/photo/CubeProfile.h"
#include "qd/photo/Document.h"
#include "qd/photo/Files.h"
#include "qd/photo/Pattern.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

namespace {
using Px = std::array<uint8_t, 4>;
Document page(int w, int h) {
    State s;
    s.width = w;
    s.height = h;
    return Document(std::move(s), "New");
}
void layer(Document& d, const char* name, const Rect& r, Px c) {
    std::vector<uint8_t> px;
    for (int i = 0; i < r.w * r.h; ++i) px.insert(px.end(), c.begin(), c.end());
    d.addPixels(name, r, px.data());
}
Px at(const Document& d, int x, int y) { const auto v = d.flat({x, y, 1, 1}); return {v[0], v[1], v[2], v[3]}; }
bool near(Px a, Px b, int by = 1) { for (size_t i = 0; i < 4; ++i) if (std::abs(a[i] - b[i]) > by) return false; return true; }
bool did(Document& d, const char* name, const std::string& args = "{}") { return run(d, name, *Json::parse(args)).ok(); }
Px turned(Px c, const std::string& args) {  // a colour after an adjustment
    Document d = page(4, 4);
    layer(d, "One", {0, 0, 4, 4}, c);
    MCHECK(did(d, "adjust.new", args));
    return at(d, 1, 1);
}
std::string file(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() / "qd-photo-match";
    std::filesystem::create_directories(dir);
    const auto u = (dir / name).u8string();
    return {u.begin(), u.end()};
}
}  // namespace

MTEST(photo_match_adjustments_by_channel_and_colour) {
    MCHECK(turned({200, 100, 50, 255}, R"({"type":"mixer","red.red":50,"red.green":50,"blue.blue":0,"blue.constant":20})") == (Px{150, 100, 51, 255}));
    MCHECK(near(turned({200, 100, 50, 255}, R"({"type":"mixer","mono":true})"), {130, 130, 130, 255}));  // 40 + 40 + 20
    // The old brightness and contrast turns about 127; the new keeps black and white where they are.
    MCHECK(near(turned({100, 127, 154, 255}, R"({"type":"brightness","legacy":true,"contrast":50})"), {73, 127, 181, 255}));
    MCHECK(turned({0, 0, 0, 255}, R"({"type":"brightness","brightness":80})")[0] == 0 && turned({255, 255, 255, 255}, R"({"type":"brightness","brightness":-80})")[0] == 255);
    // One range of hues changes its own colours, in full at its middle, by half between two, and not at all elsewhere.
    MCHECK(near(turned({200, 50, 50, 255}, R"({"type":"hue","reds.saturation":-100})"), {125, 125, 125, 255}));
    MCHECK(turned({50, 50, 200, 255}, R"({"type":"hue","reds.saturation":-100})") == (Px{50, 50, 200, 255}));
    MCHECK(near(turned({200, 50, 50, 255}, R"({"type":"hue","reds.hue":120})"), {50, 200, 50, 255}));
    // More yellow in the reds: of the ink there is, or as much as was said.
    MCHECK(near(turned({200, 50, 50, 255}, R"({"type":"selective","reds.yellow":50})"), {200, 50, 21, 255}));
    MCHECK(near(turned({200, 50, 150, 255}, R"({"type":"selective","absolute":true,"reds.yellow":50})"), {200, 50, 125, 255}));
    const Px tinted = turned({200, 50, 50, 255}, R"({"type":"bw","tint":true,"light":"#8090A0"})");  // as light as the grey, in the tint's colour
    MCHECK(std::fabs(0.3 * tinted[0] + 0.59 * tinted[1] + 0.11 * tinted[2] - 110) < 1.5 && tinted[2] > tinted[0] + 20);
    // Half way to the first eighth of a ramp a colour has gone less than half: it starts slowly.
    MCHECK(near(turned({32, 32, 32, 255}, R"({"type":"gradientMap"})"), {21, 21, 21, 255}));
}

MTEST(photo_match_a_table_of_colours) {
    // Red and blue change places in a table of two steps; between its points it is as straight as the table is.
    std::string t = "TITLE \"Swap\"\nLUT_3D_SIZE 2\n";
    for (int b = 0; b < 2; ++b) for (int g = 0; g < 2; ++g) for (int r = 0; r < 2; ++r) t += std::to_string(b) + " " + std::to_string(g) + " " + std::to_string(r) + "\n";
    const auto cube = cubeFromText(t);
    MCHECK(cube && cube->name == "Swap" && cube->rgb.size() == 24 && cubeFromText(cubeToText(*cube)) == cube);
    MCHECK(!cubeFromText("LUT_3D_SIZE 2\n0 0 0\n") && !cubeFromText("LUT_3D_SIZE 500\n") && !cubeFromText("no table") && !cubeFromText("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n"));
    Json j = Json::object();
    j["type"] = Json("lookup");
    j["table"] = Json(t);
    MCHECK(near(turned({200, 100, 50, 255}, j.dump(0)), {50, 100, 200, 255}));
}

MTEST(photo_match_knockout_and_blend_if) {
    Document d = page(20, 20);
    layer(d, "Red", {0, 0, 20, 20}, {255, 0, 0, 255});
    layer(d, "Green", {0, 0, 20, 20}, {0, 255, 0, 255});
    layer(d, "Hole", {5, 5, 10, 10}, {0, 0, 255, 255});
    MCHECK(did(d, "layer.set", R"({"fill":0,"knockout":"deep"})"));
    MCHECK(at(d, 10, 10)[3] == 0 && at(d, 1, 1) == (Px{0, 255, 0, 255}));  // through everything, as nothing is a Background
    MCHECK(did(d, "layer.set", R"({"fill":0.5})") && near(at(d, 10, 10), {0, 0, 255, 128}));
    // Seen only over what is dark enough, and fading out where the mark was parted.
    Document b = page(256, 4);
    std::vector<uint8_t> ramp;
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 256; ++x) { const auto v = static_cast<uint8_t>(x); ramp.insert(ramp.end(), {v, v, v, 255}); }
    b.addPixels("Ramp", {0, 0, 256, 4}, ramp.data());
    layer(b, "Red", {0, 0, 256, 4}, {255, 0, 0, 255});
    MCHECK(did(b, "layer.set", R"({"blending":{"under":[[0,0,100,200],[0,0,255,255],[0,0,255,255],[0,0,255,255]]}})"));
    MCHECK(at(b, 50, 1) == (Px{255, 0, 0, 255}) && at(b, 220, 1) == (Px{220, 220, 220, 255}) && at(b, 150, 1)[1] > 60 && at(b, 150, 1)[1] < 90);
    MCHECK(did(b, "layer.set", R"({"blending":{"under":[[0,0,255,255],[0,0,255,255],[0,0,255,255],[0,0,255,255]],"channels":[true,false,true]}})") && at(b, 80, 1) == (Px{255, 80, 0, 255}));
}

MTEST(photo_match_masks_feather_and_fade_as_a_file_says) {
    Document d = page(120, 60);
    layer(d, "Under", {0, 0, 120, 60}, {0, 0, 0, 255});
    layer(d, "Over", {0, 0, 120, 60}, {255, 255, 255, 255});
    MCHECK(did(d, "select.rectangle", R"({"x":0,"y":-100,"w":60,"h":300})") && did(d, "mask.add", R"({"from":"selection"})") && did(d, "select.none"));
    MCHECK(did(d, "layer.set", R"({"maskFeather":10})"));
    // Half at the edge, and as wide as a bell of that width: 84 parts in a hundred one width in.
    MCHECK(std::abs(at(d, 59, 30)[0] - 133) <= 6 && std::abs(at(d, 49, 30)[0] - 214) <= 6 && at(d, 28, 30)[0] == 255 && at(d, 100, 30)[0] == 0);
    MCHECK(did(d, "layer.set", R"({"maskFeather":0,"maskDensity":0.5})") && near(at(d, 100, 30), {128, 128, 128, 255}));
    MCHECK(did(d, "layer.set", R"({"maskFeather":6,"knockout":"shallow","shapes":false,"blending":{"self":[[0,10,200,255],[0,0,255,255],[0,0,255,255],[0,0,255,255]]}})"));
    const auto saved = saveFile(d, file("masks.psd"));
    auto back = openFile(file("masks.psd"));
    MCHECK(saved.ok() && back.ok() && back->state.layers.size() == 2);
    if (!back.ok() || back->state.layers.size() != 2) return;
    const Layer& l = back->state.layers[1];
    MCHECK(l.mask && l.mask->feather == 6 && std::fabs(l.mask->density - 0.5f) < 0.003f && l.knockout == Node::Knockout::Shallow && !l.shapes);
    MCHECK(l.blending && l.blending->self[0] == (Blending::Range{0, 10, 200, 255}) && l.blending->under == Blending{}.under);
}

MTEST(photo_match_patterns_lie_and_travel) {
    std::vector<uint8_t> px;
    for (int i = 0; i < 16; ++i) { const bool on = i % 4 == 0; px.insert(px.end(), {static_cast<uint8_t>(on ? 255 : 0), 0, static_cast<uint8_t>(on ? 0 : 255), 255}); }
    keepPattern(std::make_shared<const Pattern>(Pattern{"test-bars", "Bars", 4, 4, px}));
    MCHECK(patternOf("test-bars") && !patternOf("nobody") && knownPatterns().size() > 8);
    const Raster r = tiled(*patternOf("test-bars"), {-3, 0, 12, 4}, 1, 0, 1, 0);
    const auto redAt = [&](int x) { std::array<uint8_t, 4> v{}; r.readRow(x, 1, 1, v.data()); return v[0]; };
    MCHECK(redAt(1) == 255 && redAt(5) == 255 && redAt(-3) == 255 && redAt(2) == 0);
    const Raster half = tiled(*patternOf("test-bars"), {0, 0, 8, 2}, 0, 0, 0.25f, 0);  // blocks of four are one even colour
    std::array<uint8_t, 4> v{};
    half.readRow(3, 1, 1, v.data());
    MCHECK(std::abs(v[0] - 64) <= 1 && std::abs(v[2] - 191) <= 1);
    Document d = page(40, 40);
    layer(d, "Shape", {10, 10, 20, 20}, {9, 9, 9, 255});
    MCHECK(did(d, "effect.set", R"({"effect":"patternOverlay","pattern":"test-bars"})") && at(d, 10, 12) == (Px{255, 0, 0, 255}) && at(d, 11, 12) == (Px{0, 0, 255, 255}) && at(d, 5, 5)[3] == 0);
    const auto before = d.flat({0, 0, 40, 40});
    MCHECK(saveFile(d, file("pattern.psd")).ok());
    auto back = openFile(file("pattern.psd"));
    MCHECK(back.ok() && back->state.layers.size() == 1);
    if (back.ok()) MCHECK(Document(std::move(back->state), "Open").flat({0, 0, 40, 40}) == before);
}

MTEST(photo_match_gradients_start_slowly_and_bevels_have_two_sides) {
    Document d = page(101, 20);
    layer(d, "Shape", {0, 0, 101, 20}, {9, 9, 9, 255});
    const auto over = [&](const char* method, double smooth) { return did(d, "effect.set", std::string(R"({"effect":"gradientOverlay","gradient":{"angle":0,"method":")") + method + R"(","smoothness":)" + std::to_string(smooth) + R"(,"colours":[[0,"#000000"],[1,"#FFFFFF"]],"alphas":[[0,1],[1,1]]}})"); };
    MCHECK(over("classic", 0) && std::abs(at(d, 25, 5)[0] - 64) <= 3);
    MCHECK(over("classic", 1) && std::abs(at(d, 25, 5)[0] - 52) <= 3 && std::abs(at(d, 50, 5)[0] - 128) <= 4);
    MCHECK(over("linear", 0) && std::abs(at(d, 25, 5)[0] - 137) <= 4);  // a quarter of the light looks like more than half
    for (const char* style : {"inner", "outer", "emboss", "pillow"}) {
        Document b = page(60, 60);
        layer(b, "Page", {0, 0, 60, 60}, {128, 128, 128, 255});
        layer(b, "Box", {20, 20, 20, 20}, {128, 128, 128, 255});
        MCHECK(did(b, "effect.set", std::string(R"({"effect":"bevel","size":6,"bevel":")") + style + "\"}"));
        const bool inside = at(b, 21, 30) != at(b, 30, 30), outside = at(b, 18, 30) != at(b, 2, 2);
        MCHECK(inside == (style != std::string("outer")) && outside == (style != std::string("inner")));
    }
    // A glow through a gradient has its first colour at the edge.
    Document g = page(60, 60);
    layer(g, "Box", {20, 20, 20, 20}, {0, 0, 0, 255});
    MCHECK(did(g, "effect.set", R"({"effect":"outerGlow","size":12,"opacity":1,"blend":"norm","useGradient":true,"gradient":{"colours":[[0,"#FF0000"],[1,"#0000FF"]],"alphas":[[0,1],[1,0]]}})"));
    MCHECK(at(g, 19, 30)[0] > 200 && at(g, 11, 30)[2] > at(g, 11, 30)[0]);
}

MTEST(photo_match_every_adjustment_comes_back_from_a_file) {
    std::string t = "TITLE \"Odd\"\nLUT_3D_SIZE 3\n";
    for (int i = 0; i < 27; ++i) t += std::to_string(i % 3 / 2.0) + " " + std::to_string(i / 26.0) + " " + std::to_string(1 - i / 9 / 2.0) + "\n";
    Json table = Json::object();
    table["type"] = Json("lookup");
    table["table"] = Json(t);
    const std::string all[] = {R"({"type":"brightness","brightness":40,"contrast":-20})", R"({"type":"brightness","legacy":true,"brightness":40,"contrast":-20})", R"({"type":"vibrance","vibrance":60,"saturation":-10})",
        R"({"type":"bw","reds":90,"blues":-40,"tint":true,"light":"#C08040"})", R"({"type":"filter","light":"#EC8A00","density":45,"luminosity":0})", R"({"type":"gradientMap","dark":"#102040","light":"#FFE0A0","reverse":true})",
        R"({"type":"gradientMap","ramp":[[0,"#000000"],[0.25,"#FF0000"],[1,"#FFFFFF"]]})", R"({"type":"balance","shadows.red":30,"blue":-50,"highlights.green":20})", R"({"type":"mixer","red.red":50,"red.blue":60,"green.constant":-10})",
        R"({"type":"selective","absolute":true,"reds.cyan":50,"neutrals.black":-30})", R"({"type":"hue","reds.hue":40,"blues.saturation":-60})", table.dump(0)};
    std::vector<uint8_t> px;
    for (int i = 0; i < 32 * 32; ++i) px.insert(px.end(), {static_cast<uint8_t>(i % 32 * 8), static_cast<uint8_t>(i / 32 * 8), static_cast<uint8_t>((i * 7) % 256), 255});
    for (const std::string& a : all) {
        Document d = page(32, 32);
        d.addPixels("One", {0, 0, 32, 32}, px.data());
        const auto plain = d.flat({0, 0, 32, 32});
        MCHECK(did(d, "adjust.new", a));
        const auto before = d.flat({0, 0, 32, 32});
        const auto saved = saveFile(d, file("adjust.psd"));
        auto back = openFile(file("adjust.psd"));
        MCHECK(before != plain && saved.ok() && back.ok());
        if (!back.ok()) continue;
        const auto after = Document(std::move(back->state), "Open").flat({0, 0, 32, 32});
        int most = 0;
        for (size_t i = 0; i < before.size(); ++i) most = std::max(most, std::abs(before[i] - after[i]));
        MCHECK(most <= 1);
        if (most > 1) std::printf("  off by %d: %s\n", most, a.substr(0, 90).c_str());
    }
    // The table by itself, as a profile says it.
    const auto cube = cubeFromText(t);
    const std::string icc = cubeToProfile(*cube);
    const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(icc.data()), icc.size());
    const auto again = cubeFromProfile(bytes);
    MCHECK(again && again->size == 3 && again->rgb.size() == cube->rgb.size());
    if (again) for (size_t i = 0; i < cube->rgb.size(); ++i) if (std::fabs(again->rgb[i] - cube->rgb[i]) > 1e-4f) { MCHECK(!"the table changed"); break; }
    for (size_t n = 0; n < icc.size(); n += 13) MCHECK(!cubeFromProfile(bytes.first(n)));  // cut short, it is no table
}

MTEST(photo_match_a_blur_grows_evenly_from_nothing) {
    // A white line one pixel wide: how wide it has become says how far the blur really went.
    const auto spread = [](double radius) {
        Document d = page(160, 3);
        layer(d, "Under", {0, 0, 160, 3}, {0, 0, 0, 255});
        std::vector<uint8_t> px;
        for (int i = 0; i < 160 * 3; ++i) { const uint8_t v = i % 160 >= 60 && i % 160 < 100 ? 255 : 0; px.insert(px.end(), {v, v, v, 255}); }
        d.addPixels("Bar", {0, 0, 160, 3}, px.data());
        MCHECK(did(d, "filter.blur", "{\"radius\":" + std::to_string(radius) + "}"));
        double all = 0, wide = 0, before = 0;  // the edge's steps are the bell itself
        for (int x = 20; x < 80; ++x) { const double v = at(d, x, 1)[0], step = v - before; before = v; all += step; wide += step * (x - 59.5) * (x - 59.5); }
        return std::sqrt(wide / all);
    };
    double last = 0.49;  // a step from one pixel to the next is itself half a pixel off
    for (const double r : {0.3, 0.5, 0.8, 1.0, 1.7, 2.5, 4.0, 6.3}) {
        const double got = spread(r), wide = std::sqrt(got * got - 0.25);
        if (!(got > last && std::fabs(wide - r) < 0.17)) std::printf("  a blur of %.2f is %.3f wide\n", r, wide);
        MCHECK(got > last && std::fabs(wide - r) < (r < 0.5 ? 0.25 : 0.17));  // Photoshop's smallest ones are wider than they say
        last = got;
    }
}

// The colours Photoshop 28 made of six colours, on the owner's machine, by the script tools/fotodraft/make_reference.py
// writes. The whole picture is held against it by "foto-flat --reference"; this keeps what was won.
MTEST(photo_match_the_colours_photoshop_made) {
    constexpr std::array<std::array<uint8_t, 3>, 6> from{{{150, 0, 0}, {148, 205, 82}, {197, 156, 222}, {246, 41, 82}, {65, 0, 246}, {213, 189, 8}}};
    struct Made { const char *cmd, *args; std::array<std::array<uint8_t, 3>, 6> to; };
    const std::vector<Made> all{
        {"image.adjust", R"({"type":"brightness","brightness":-50,"contrast":0})", {{{110, 0, 0}, {109, 162, 60}, {153, 115, 183}, {225, 30, 60}, {47, 0, 225}, {171, 145, 6}}}},
        {"image.adjust", R"({"type":"brightness","brightness":0,"contrast":100})", {{{164, 0, 0}, {161, 228, 60}, {221, 173, 241}, {252, 20, 60}, {41, 0, 252}, {234, 213, 2}}}},
        {"image.adjust", R"({"type":"brightness","brightness":60,"contrast":40})", {{{211, 0, 0}, {209, 243, 117}, {240, 216, 249}, {254, 50, 117}, {87, 0, 254}, {246, 237, 8}}}},
        {"image.adjust", R"({"type":"vibrance","vibrance":50,"saturation":0})", {{{150, 0, 0}, {145, 206, 67}, {194, 144, 223}, {246, 31, 78}, {65, 0, 246}, {213, 189, 5}}}},
        {"image.adjust", R"({"type":"vibrance","vibrance":-50,"saturation":0})", {{{150, 55, 55}, {159, 201, 120}, {201, 180, 216}, {246, 107, 124}, {112, 95, 246}, {213, 192, 83}}}},
        {"image.adjust", R"({"type":"vibrance","vibrance":0,"saturation":-50})", {{{123, 59, 59}, {171, 198, 149}, {184, 163, 198}, {204, 109, 118}, {52, 21, 182}, {205, 193, 144}}}},
        {"image.adjust", R"({"type":"exposure","exposure":0.7,"offset":0.02,"gamma":1.2})", {{{200, 58, 58}, {198, 255, 126}, {249, 206, 255}, {255, 81, 126}, {107, 58, 255}, {255, 241, 59}}}},
        {"image.adjust", R"({"type":"hue","hue":20,"saturation":30,"lightness":10})", {{{185, 61, 0}, {106, 233, 75}, {233, 153, 237}, {255, 81, 54}, {159, 17, 255}, {195, 249, 0}}}},
        {"image.adjust", R"({"type":"hue","colorize":1,"hue":-150,"saturation":60,"lightness":0})", {{{30, 74, 120}, {76, 142, 210}, {150, 189, 229}, {76, 142, 210}, {49, 122, 197}, {44, 109, 176}}}},
        {"image.adjust", R"({"type":"balance","luminosity":0,"shadows.red":0,"shadows.green":-60,"shadows.blue":0})", {{{150, 0, 0}, {148, 177, 82}, {197, 107, 222}, {246, 0, 82}, {65, 0, 246}, {213, 153, 8}}}},
        {"image.adjust", R"({"type":"balance","luminosity":1,"red":60,"green":0,"blue":0})", {{{166, 0, 0}, {164, 195, 63}, {207, 139, 215}, {248, 27, 63}, {84, 0, 244}, {220, 176, 4}}}},
        {"image.adjust", R"({"type":"balance","luminosity":0,"highlights.red":0,"highlights.green":0,"highlights.blue":100})", {{{150, 0, 0}, {148, 205, 162}, {197, 156, 255}, {246, 41, 162}, {65, 0, 255}, {213, 189, 30}}}},
        {"image.adjust", R"({"type":"levels","black":20,"white":220,"gamma":1.4,"outBlack":10,"outWhite":240})", {{{180, 10, 10}, {177, 227, 109}, {221, 184, 240}, {240, 56, 109}, {88, 10, 240}, {235, 214, 10}}}},
        {"image.adjust", R"({"type":"curves","points":[[0,30],[100,180],[160,90],[255,220]]})", {{{101, 30, 30}, {104, 112, 184}, {101, 94, 143}, {198, 131, 184}, {171, 30, 198}, {126, 92, 51}}}},
        {"image.adjust", R"({"type":"filter","light":"#EC8A00","density":25,"luminosity":1})", {{{144, 2, 2}, {158, 200, 80}, {206, 154, 209}, {250, 37, 88}, {79, 1, 209}, {217, 185, 13}}}},
        {"image.adjust", R"({"type":"filter","light":"#EC8A00","density":80,"luminosity":0})", {{{120, 0, 0}, {141, 141, 0}, {184, 96, 111}, {201, 0, 35}, {109, 0, 128}, {183, 126, 0}}}},
        {"image.adjust", R"({"type":"bw","reds":150,"yellows":-50,"greens":100,"cyans":-100,"blues":200,"magentas":0})", {{{225, 225, 225}, {106, 106, 106}, {206, 206, 206}, {255, 255, 255}, {255, 255, 255}, {0, 0, 0}}}},
        {"image.adjust", R"({"type":"mixer","red.red":60,"red.green":50,"red.blue":-10,"red.constant":5,"green.green":80,"green.blue":20,"blue.red":30,"blue.blue":60,"blue.constant":-5})", {{{103, 0, 32}, {196, 180, 81}, {187, 169, 179}, {173, 49, 110}, {27, 49, 154}, {234, 153, 56}}}},
        {"image.desaturate", R"({})", {{{75, 75, 75}, {143, 143, 143}, {189, 189, 189}, {143, 143, 143}, {123, 123, 123}, {110, 110, 110}}}},
    };
    for (const Made& m : all) {
        Document d = page(24, 4);
        std::vector<uint8_t> px;
        for (int i = 0; i < 24 * 4; ++i) { const auto& c = from[static_cast<size_t>(i % 24) / 4]; px.insert(px.end(), {c[0], c[1], c[2], 255}); }
        d.addPixels("Six", {0, 0, 24, 4}, px.data());
        MCHECK(did(d, m.cmd, m.args));
        for (size_t i = 0; i < 6; ++i) {
            const Px got = at(d, static_cast<int>(i) * 4 + 1, 1), want{m.to[i][0], m.to[i][1], m.to[i][2], 255};
            if (!near(got, want, 3)) std::printf("  %s: %d %d %d, and Photoshop %d %d %d\n", m.args, got[0], got[1], got[2], want[0], want[1], want[2]);
            MCHECK(near(got, want, 3));
        }
    }
}

// One white pixel on black: what each of these leaves of it, and where.
MTEST(photo_match_small_filters_weigh_as_photoshop) {
    const auto dot = [](const char* args) {
        Document d = page(31, 31);
        layer(d, "Black", {0, 0, 31, 31}, {0, 0, 0, 255});
        std::vector<uint8_t> px(31 * 31 * 4, 0);
        for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
        std::fill_n(px.begin() + (15 * 31 + 15) * 4, 3, uint8_t{255});
        d.addPixels("Dot", {0, 0, 31, 31}, px.data());
        MCHECK(did(d, "filter.run", args));
        return d;
    };
    const Document once = dot(R"({"type":"blurOnce"})"), more = dot(R"({"type":"blurMore"})"), down = dot(R"({"type":"motion","angle":90,"distance":7})");
    MCHECK(near(at(once, 15, 15), {128, 128, 128, 255}) && near(at(once, 14, 15), {32, 32, 32, 255}) && at(once, 14, 14)[0] == 0);
    MCHECK(near(at(more, 15, 15), {36, 36, 36, 255}) && near(at(more, 15, 16), {36, 36, 36, 255}) && near(at(more, 16, 16), {18, 18, 18, 255}));
    int lit = 0;
    for (int y = 0; y < 31; ++y) lit += at(down, 15, y)[0] > 0;
    MCHECK(lit == 8 && at(down, 14, 15)[0] == 0);  // eight rows, not seven, and no spill to the side

    // Smart Blur's edges are one pixel wide, on the near side of each step.
    Document s = page(20, 8);
    layer(s, "Half", {0, 0, 20, 8}, {0, 0, 0, 255});
    std::vector<uint8_t> px;
    for (int i = 0; i < 20 * 8; ++i) { const uint8_t v = i % 20 < 10 ? 0 : 255; px.insert(px.end(), {v, v, v, 255}); }
    s.addPixels("Step", {0, 0, 20, 8}, px.data());
    MCHECK(did(s, "filter.run", R"({"type":"smart","radius":3,"threshold":30,"mode":"edges"})"));
    MCHECK(at(s, 9, 4)[0] == 255 && at(s, 8, 4)[0] == 0 && at(s, 10, 4)[0] == 0);
}
