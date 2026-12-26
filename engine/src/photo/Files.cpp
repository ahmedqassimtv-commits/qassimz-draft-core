#include "qd/photo/Files.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "PsdOut.h"
#include "TypePsd.h"
#include "qd/core/SafeFile.h"
#include "qd/image/Image.h"
#include "qd/interop/Psd.h"
#include "qd/interop/PsdDescriptor.h"
#include "qd/media/Media.h"
#include "qd/photo/Commands.h"
#include "qd/photo/CubeProfile.h"
#include "qd/photo/EffectsPsd.h"
#include "qd/photo/Pattern.h"
#include "qd/photo/RawFile.h"
#include "qd/project/Package.h"
#include "qd/text/Text.h"

namespace qd::photo {
namespace {

std::string extensionOf(const std::string& path) {
    const std::string name = path.substr(path.find_last_of("/\\") + 1);
    const size_t dot = name.rfind('.');
    std::string e = dot == std::string::npos ? std::string() : name.substr(dot);
    std::ranges::transform(e, e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e;
}
std::string stemOf(const std::string& path) {
    const std::string name = path.substr(path.find_last_of("/\\") + 1);
    return name.substr(0, name.rfind('.'));
}

std::vector<uint8_t> bytesOf(const Image& img) {
    std::vector<uint8_t> px(img.pixelCount() * 4);
    if (!px.empty()) img.toRGBA8(px.data(), img.width() * 4);
    return px;
}
std::shared_ptr<const Raster> rasterOf(const Image& img) {
    auto r = std::make_shared<Raster>(4);
    if (!img.empty()) {
        r->write({0, 0, img.width(), img.height()}, bytesOf(img).data());
        r->prune();
    }
    return r;
}

// ---------------------------------------------------------------- .ftd: the ZIP of docs/FILE_FORMAT.md

constexpr const char* kMime = "application/x-effectdraft-fotodraft";

Result<void> saveFtd(const Document& doc, const std::string& path) {
    std::vector<std::shared_ptr<const Raster>> rasters;
    const Json tree = treeToJson(doc.state(), rasters);
    ZipArchive zip;
    zip.add("mimetype", std::string(kMime), false);
    Json manifest = Json::object();
    manifest["format"] = Json("effectdraft");
    manifest["version"] = Json(1);
    manifest["kind"] = Json("photo");
    manifest["app"] = Json("FotoDraft");
    zip.add("manifest.json", manifest.dump());
    zip.add("project.json", tree.dump());
    for (size_t i = 0; i < rasters.size(); ++i) zip.add("layers/" + std::to_string(i) + ".ftimg", pack(*rasters[i]));
    return zip.write(path);
}

Result<Opened> openFtd(const std::string& path) {
    auto zip = ZipArchive::read(path);
    if (!zip) return zip.error();
    const auto* text = zip->find("project.json");
    if (!text) return makeError("not a FotoDraft document");
    auto tree = Json::parse(std::string_view(reinterpret_cast<const char*>(text->data()), text->size()));
    if (!tree) return makeError("the document is damaged: " + tree.error().message);
    std::vector<std::shared_ptr<const Raster>> rasters;
    while (const auto* part = zip->find("layers/" + std::to_string(rasters.size()) + ".ftimg")) {
        auto r = unpack(*part);
        if (!r) return r.error();
        rasters.push_back(std::make_shared<const Raster>(std::move(*r)));
    }
    auto state = treeFromJson(*tree, rasters);
    if (!state) return state.error();
    return Opened{std::move(*state), {}};
}

// ---------------------------------------------------------------- .psd adjustments: the ones whose block says it all

struct Bytes {
    const std::vector<uint8_t>& b;
    size_t at = 0;
    bool has(size_t n) const { return at + n <= b.size(); }
    int u8() { return has(1) ? b[at++] : 0; }
    int u16() { const int a = u8(); return a << 8 | u8(); }
    int i16() { return static_cast<int16_t>(u16()); }
    float f32() { const uint32_t a = static_cast<uint32_t>(u16()) << 16; return std::bit_cast<float>(a | static_cast<uint32_t>(u16())); }
};
struct Writer {
    std::vector<uint8_t> b;
    void u8(int v) { b.push_back(static_cast<uint8_t>(v)); }
    void u16(int v) { u8(v >> 8); u8(v); }
    void f32(float v) { const auto u = std::bit_cast<uint32_t>(v); u16(static_cast<int>(u >> 16)); u16(static_cast<int>(u & 0xFFFF)); }
};

// False when the block says something our adjustment cannot.
constexpr std::array<const char*, 6> kHueRanges{"reds.", "yellows.", "greens.", "cyans.", "blues.", "magentas."};
constexpr std::array<const char*, 9> kInkRanges{"reds.", "yellows.", "greens.", "cyans.", "blues.", "magentas.", "whites.", "neutrals.", "blacks."};
bool adjustFromPsd(const std::string& key, const std::vector<uint8_t>& data, Adjustment& a) {
    Bytes r{data};
    const auto described = [&](size_t skip) {
        if (data.size() <= skip) return Json();
        auto j = psd::readDescriptor(std::span(data).subspan(skip));
        return j ? std::move(*j) : Json();
    };
    const auto three = [](double x, double y, double z) { const auto v = [](double k) { return static_cast<uint8_t>(std::lround(std::clamp(k, 0.0, 255.0))); }; return std::array<uint8_t, 3>{v(x), v(y), v(z)}; };
    if (key == "CgEd") {
        const Json j = described(4);
        if (!j.at("Brgh").isNumber()) return false;  // the others say it in a block of their own
        a.type = "brightness";
        a.set("brightness", j.at("Brgh").asNumber());
        a.set("contrast", j.at("Cntr").asNumber());
        a.set("legacy", j.at("useLegacy").asBool() ? 1 : 0);
        return true;
    }
    if (key == "vibA") {
        const Json j = described(4);
        a.type = "vibrance";
        a.set("vibrance", j.at("vibrance").asNumber());
        a.set("saturation", j.at("Strt").asNumber());
        return j.isObject();
    }
    if (key == "blwh") {
        const Json j = described(4);
        a.type = "bw";
        // As the file says, also past where the sliders end.
        for (const auto& [name, k] : std::initializer_list<std::pair<const char*, const char*>>{{"reds", "Rd"}, {"yellows", "Yllw"}, {"greens", "Grn"}, {"cyans", "Cyn"}, {"blues", "Bl"}, {"magentas", "Mgnt"}}) if (const double v = j.at(k).asNumber(); std::isfinite(v)) a.values.emplace_back(name, std::clamp(v, -10000.0, 10000.0));
        a.set("tint", j.at("useTint").asBool() ? 1 : 0);
        if (const Json& c = j.at("tintColor"); c.isObject()) a.light = three(c.at("Rd").asNumber(), c.at("Grn").asNumber(), c.at("Bl").asNumber());
        return j.isObject();
    }
    if (key == "blnc") {
        a.type = "balance";
        for (const std::string part : {"shadows.", "", "highlights."}) for (const char* c : {"red", "green", "blue"}) a.set(part + c, r.i16());
        a.set("luminosity", r.u8());
        return true;
    }
    if (key == "mixr") {
        a.type = "mixer";
        r.u16();
        const bool mono = r.u16() != 0;
        a.set("mono", mono);
        for (const std::string to : {"red.", "green.", "blue."}) {
            if (!r.has(10)) break;
            int v[5];
            for (int& k : v) k = r.i16();
            for (int i = 0; i < 4; ++i) a.set((mono ? std::string("grey.") : to) + std::array{"red", "green", "blue", "constant"}[static_cast<size_t>(i)], v[i < 3 ? i : 4]);
            if (mono) break;
        }
        return true;
    }
    if (key == "selc") {
        a.type = "selective";
        r.u16();
        a.set("absolute", r.u16() ? 1 : 0);
        for (int i = 0; i < 4; ++i) r.u16();
        for (const std::string k : kInkRanges) for (const char* ink : {"cyan", "magenta", "yellow", "black"}) a.set(k + ink, r.i16());
        return true;
    }
    if (key == "phfl") {
        a.type = "filter";
        const int version = r.u16();
        const auto lab = [&](double L, double A, double B) {  // to sRGB, by way of the D50 white the file means
            const double fy = (L + 16) / 116, fx = fy + A / 500, fz = fy - B / 200;
            const auto f = [](double t) { return t > 6.0 / 29 ? t * t * t : (t - 4.0 / 29) * 108 / 841; };
            const double X = 0.9642 * f(fx), Y = f(fy), Z = 0.8249 * f(fz);
            const auto g = [](double v) { v = std::clamp(v, 0.0, 1.0); return 255 * (v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055); };
            a.light = three(g(3.1339 * X - 1.6169 * Y - 0.4906 * Z), g(-0.9785 * X + 1.9160 * Y + 0.0333 * Z), g(0.0720 * X - 0.2290 * Y + 1.4057 * Z));
        };
        if (version == 3) {
            const auto fixed = [&] { const int hi = r.u16(), lo = r.u16(); return static_cast<double>(static_cast<int32_t>(static_cast<uint32_t>(hi) << 16 | static_cast<uint32_t>(lo))) / 65536; };
            const double X = fixed(), Y = fixed(), Z = fixed();
            const auto g = [](double v) { v = std::clamp(v, 0.0, 1.0); return 255 * (v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055); };
            a.light = three(g(3.1339 * X - 1.6169 * Y - 0.4906 * Z), g(-0.9785 * X + 1.9160 * Y + 0.0333 * Z), g(0.0720 * X - 0.2290 * Y + 1.4057 * Z));
        } else {
            const int space = r.u16();
            const double x = r.i16(), y = r.i16(), z = r.i16();
            r.u16();
            if (space == 7) lab(x / 100, y / 100, z / 100);
            else if (space == 0) a.light = three((static_cast<int>(x) & 0xFFFF) / 257.0, (static_cast<int>(y) & 0xFFFF) / 257.0, (static_cast<int>(z) & 0xFFFF) / 257.0);
            else return false;
        }
        r.u16();
        a.set("density", r.u16());
        a.set("luminosity", r.u8() ? 1 : 0);
        return true;
    }
    if (key == "grdm") {
        a.type = "gradientMap";
        const int version = r.u16();
        a.set("reverse", r.u8() ? 1 : 0);
        r.u8();
        if (version == 3) { r.u16(); r.u16(); }  // how it goes from stop to stop
        const int letters = r.u16() << 16 | r.u16();
        if (letters < 0 || !r.has(static_cast<size_t>(letters) * 2)) return false;
        r.at += static_cast<size_t>(letters) * 2;
        const int stops = r.u16();
        for (int i = 0; i < stops && i < 200 && r.has(20); ++i) {
            const int hi = r.u16(), at = hi << 16 | r.u16(), midHi = r.u16(), mid = midHi << 16 | r.u16(), space = r.u16();
            const double x = r.u16() / 257.0, y = r.u16() / 257.0, z = r.u16() / 257.0;
            r.u16(); r.u16();
            if (space != 0) return false;
            const auto c = three(x, y, z);
            const float place = std::clamp(static_cast<float>(at) / 4096, 0.0f, 1.0f);
            if (!a.ramp.empty() && mid != 50) {
                const auto& [p, q] = a.ramp.back();
                a.ramp.emplace_back(p + (place - p) * static_cast<float>(mid) / 100, three((q[0] + c[0]) / 2.0, (q[1] + c[1]) / 2.0, (q[2] + c[2]) / 2.0));
            }
            a.ramp.emplace_back(place, c);
        }
        if (a.ramp.size() < 2) return false;
        a.dark = a.ramp.front().second;
        a.light = a.ramp.back().second;
        return true;
    }
    if (key == "clrL") {
        const Json j = described(6);
        a.type = "lookup";
        if (!j.isObject()) return false;
        const std::string text = j.at("LUT3DFileData").asString(), link = j.at("profile").asString();
        auto c = cubeFromText(text);
        if (!c) c = cubeFromProfile({reinterpret_cast<const uint8_t*>(link.data()), link.size()});  // the same table, whatever the file was
        if (c) {
            if (c->name.empty()) { const std::string n = j.at("Nm").asString(); c->name = n.substr(n.find_last_of("/\\") + 1); }
            a.cube = std::make_shared<const Cube>(std::move(*c));
        }
        return a.cube || (text.empty() && link.empty());  // one that nothing was chosen for does nothing
    }
    if (key == "nvrt") { a.type = "invert"; return true; }
    if (key == "post") { a.type = "posterize"; a.set("levels", r.u16()); return true; }
    if (key == "thrs") { a.type = "threshold"; a.set("level", r.u16()); return true; }
    if (key == "expA") {
        a.type = "exposure";
        r.u16();
        a.set("exposure", r.f32());
        a.set("offset", r.f32());
        a.set("gamma", r.f32());
        return true;
    }
    if (key == "levl") {
        a.type = "levels";
        r.u16();
        for (const char* of : {"", "red.", "green.", "blue."}) {
            if (!r.has(10)) break;
            for (const char* v : {"black", "white", "outBlack", "outWhite", "gamma"}) {
                const int n = r.u16();
                a.set(std::string(of) + v, v[0] == 'g' ? n / 100.0 : n);
            }
        }
        return true;
    }
    if (key == "brit") {  // the old block; newer files say it again, with more, in "CgEd"
        a.type = "brightness";
        a.set("brightness", r.i16());
        a.set("contrast", r.i16());
        a.set("legacy", 1);
        return true;
    }
    if (key == "hue2") {
        a.type = "hue";
        r.u16();
        const bool colorize = r.u8() != 0;
        r.u8();
        const int ch = r.i16(), cs = r.i16(), cl = r.i16(), h = r.i16(), s = r.i16(), l = r.i16();
        a.set("colorize", colorize);
        a.set("hue", colorize ? (ch > 180 ? ch - 360 : ch) : h);
        a.set("saturation", colorize ? cs : s);
        a.set("lightness", colorize ? cl : l);
        for (int range = 0; range < 6 && r.has(14); ++range) {  // the six colour ranges
            const std::string k = kHueRanges[static_cast<size_t>(range)];
            for (const char* v : {"from", "solid", "until", "to"}) a.set(k + v, r.u16());
            for (const char* v : {"hue", "saturation", "lightness"}) a.set(k + v, r.i16());
        }
        return true;
    }
    if (key == "curv") {
        a.type = "curves";
        a.points = {{0, 0}, {255, 255}};
        r.u8();
        r.u16();
        const unsigned which = static_cast<unsigned>(r.u16()) << 16 | static_cast<unsigned>(r.u16());
        for (int c = 0; c < 4; ++c) {
            if (!(which >> c & 1)) continue;
            std::vector<std::pair<float, float>> p;
            const int n = r.u16();
            for (int i = 0; i < n && i < 64; ++i) {
                const int out = r.u16(), in = r.u16();
                p.emplace_back(static_cast<float>(std::min(in, 255)), static_cast<float>(std::min(out, 255)));
            }
            std::ranges::sort(p);
            if (p.size() < 2) continue;
            (c == 0 ? a.points : a.single[static_cast<size_t>(c) - 1]) = std::move(p);
        }
        return true;
    }
    return false;
}

std::vector<uint8_t> newBrightness(const Adjustment& a) {
    PsdOut o;
    o.u32(16); o.open("null", 7);
    o.whole("Vrsn", 1); o.whole("Brgh", static_cast<int>(std::lround(a.value("brightness")))); o.whole("Cntr", static_cast<int>(std::lround(a.value("contrast"))));
    o.whole("means", 127); o.flag("Lab", false); o.flag("useLegacy", false); o.flag("Auto", false);
    return std::move(o.b);
}

bool adjustToPsd(const Adjustment& a, std::string& key, std::vector<uint8_t>& data) {
    Writer w;
    const auto n = [&](std::string_view name) { return static_cast<int>(std::lround(a.value(name))); };
    if (a.type == "invert") key = "nvrt";
    else if (a.type == "posterize") { key = "post"; w.u16(n("levels")); w.u16(0); }
    else if (a.type == "threshold") { key = "thrs"; w.u16(n("level")); w.u16(0); }
    else if (a.type == "exposure") {
        key = "expA";
        w.u16(1);
        for (const auto* v : {"exposure", "offset", "gamma"}) w.f32(static_cast<float>(a.value(v)));
    } else if (a.type == "levels") {
        key = "levl";
        w.u16(2);
        for (int i = 0; i < 29; ++i) {
            constexpr std::array<const char*, 4> of{"", "red.", "green.", "blue."};
            if (i >= 4) {
                for (const int plain : {0, 255, 0, 255, 100}) w.u16(plain);
                continue;
            }
            const std::string c = of[static_cast<size_t>(i)];
            for (const char* v : {"black", "white", "outBlack", "outWhite"}) w.u16(n(c + v));
            w.u16(static_cast<int>(std::lround(a.value(c + "gamma") * 100)));
        }
    } else if (a.type == "hue") {
        key = "hue2";
        const bool colorize = a.value("colorize") >= 0.5;
        w.u16(2); w.u8(colorize); w.u8(0);
        const int h = n("hue"), s = n("saturation"), l = n("lightness");
        w.u16(colorize ? (h + 360) % 360 : 0); w.u16(colorize ? std::max(0, s) : 25); w.u16(colorize ? l : 0);
        w.u16(colorize ? 0 : h); w.u16(colorize ? 0 : s); w.u16(colorize ? 0 : l);
        for (const std::string k : kHueRanges) for (const char* v : {"from", "solid", "until", "to", "hue", "saturation", "lightness"}) w.u16(n(k + v));
    } else if (a.type == "curves") {
        const std::array<const Adjustment::Points*, 4> all{&a.points, &a.single[0], &a.single[1], &a.single[2]};
        int which = 0;
        for (size_t c = 0; c < 4; ++c) {
            if (all[c]->size() > 19) return false;
            if (all[c]->size() >= 2) which |= 1 << c;
        }
        key = "curv";
        w.u8(0); w.u16(1); w.u16(0); w.u16(which);
        for (size_t c = 0; c < 4; ++c) {
            if (!(which >> c & 1)) continue;
            w.u16(static_cast<int>(all[c]->size()));
            for (const auto& [in, out] : *all[c]) { w.u16(static_cast<int>(std::lround(out))); w.u16(static_cast<int>(std::lround(in))); }
        }
    } else if (a.type == "brightness" && a.value("legacy") >= 0.5) {
        key = "brit";
        w.u16(n("brightness")); w.u16(n("contrast")); w.u16(127); w.u16(0);
    } else if (a.type == "balance") {
        key = "blnc";
        for (const std::string part : {"shadows.", "", "highlights."}) for (const char* c : {"red", "green", "blue"}) w.u16(n(part + c));
        w.u8(n("luminosity"));
        w.u8(0);
    } else if (a.type == "mixer") {
        key = "mixr";
        const bool mono = a.value("mono") >= 0.5;
        w.u16(1); w.u16(mono);
        for (const std::string to : {"red.", "green.", "blue."}) {
            const std::string k = mono ? std::string("grey.") : to;
            w.u16(n(k + "red")); w.u16(n(k + "green")); w.u16(n(k + "blue")); w.u16(0); w.u16(n(k + "constant"));
        }
        for (int i = 0; i < 5; ++i) w.u16(0);
    } else if (a.type == "selective") {
        key = "selc";
        w.u16(1); w.u16(a.value("absolute") >= 0.5);
        for (int i = 0; i < 4; ++i) w.u16(0);
        for (const std::string k : kInkRanges) for (const char* ink : {"cyan", "magenta", "yellow", "black"}) w.u16(n(k + ink));
    } else if (a.type == "brightness") {
        key = "brit";  // says nothing, for programs that know no better; newBrightness says it
        for (int i = 0; i < 4; ++i) w.u16(0);
    } else if (a.type == "vibrance") {
        key = "vibA";
        PsdOut o;
        o.u32(16); o.open("null", 2);
        o.whole("vibrance", n("vibrance")); o.whole("Strt", n("saturation"));
        w.b = std::move(o.b);
    } else if (a.type == "bw") {
        key = "blwh";
        PsdOut o;
        o.u32(16); o.open("null", 10);
        for (const auto& [k, name] : std::initializer_list<std::pair<const char*, const char*>>{{"Rd", "reds"}, {"Yllw", "yellows"}, {"Grn", "greens"}, {"Cyn", "cyans"}, {"Bl", "blues"}, {"Mgnt", "magentas"}}) o.whole(k, n(name));
        o.flag("useTint", a.value("tint") >= 0.5);
        o.object("tintColor", "RGBC", 3); o.real("Rd", a.light[0]); o.real("Grn", a.light[1]); o.real("Bl", a.light[2]);
        o.whole("bwPresetKind", 2); o.words("blackAndWhitePresetFileName", "");
        w.b = std::move(o.b);
    } else if (a.type == "filter") {
        key = "phfl";
        const auto line = [](double v) { v /= 255; return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        const double r = line(a.light[0]), g = line(a.light[1]), b = line(a.light[2]);
        const auto f = [](double t) { return t > 216.0 / 24389 ? std::cbrt(t) : t * 841 / 108 + 4.0 / 29; };
        const double x = f((0.4360 * r + 0.3851 * g + 0.1431 * b) / 0.9642), y = f(0.2225 * r + 0.7169 * g + 0.0606 * b), z = f((0.0139 * r + 0.0971 * g + 0.7141 * b) / 0.8249);
        w.u16(2); w.u16(7);
        for (const double v : {116 * y - 16, 500 * (x - y), 200 * (y - z)}) w.u16(static_cast<int>(std::lround(v * 100)));
        w.u16(0); w.u16(0); w.u16(n("density")); w.u8(n("luminosity")); w.u8(0); w.u16(0);
    } else if (a.type == "gradientMap") {
        key = "grdm";
        auto ramp = a.ramp;
        if (ramp.size() < 2) ramp = {{0.0f, a.dark}, {1.0f, a.light}};
        w.u16(1); w.u8(a.value("reverse") >= 0.5); w.u8(0);
        w.u16(0); w.u16(7);
        for (const char c : std::string_view("Custom\0", 7)) w.u16(c);
        const auto place = [&](float t) { w.u16(0); w.u16(static_cast<int>(std::lround(t * 4096))); w.u16(0); w.u16(50); };
        w.u16(static_cast<int>(ramp.size()));
        for (const auto& [t, c] : ramp) { place(t); w.u16(0); for (const uint8_t v : c) w.u16(v * 257); w.u16(0); w.u16(0); }
        w.u16(2);
        for (const float t : {0.0f, 1.0f}) { place(t); w.u16(255); }
        // No noise, but what it would have been: roughness, colour model, the least and the most.
        w.u16(2); w.u16(4096); w.u16(32); w.u16(0); w.u16(0); w.u16(0); w.u16(0); w.u16(0); w.u16(0); w.u16(2048); w.u16(3);
        for (int k = 0; k < 8; ++k) w.u16(k < 4 ? 0 : 32768);
        w.u16(0);
    } else if (a.type == "lookup") {
        key = "clrL";
        PsdOut o;
        o.u16(1); o.u32(16); o.open("null", a.cube ? 9 : 0);
        if (a.cube) {
            const std::string name = (a.cube->name.empty() ? std::string("Color Lookup") : a.cube->name) + ".cube";
            o.choice("lookupType", "colorLookupType", "3DLUT"); o.words("Nm", name); o.flag("Dthr", true);
            o.data("profile", cubeToProfile(*a.cube));
            o.choice("LUTFormat", "LUTFormatType", "LUTFormatCUBE"); o.choice("dataOrder", "colorLookupOrder", "rgbOrder"); o.choice("tableOrder", "colorLookupOrder", "bgrOrder");
            o.data("LUT3DFileData", cubeToText(*a.cube)); o.words("LUT3DFileName", name);
        }
        w.b = std::move(o.b);
    } else return false;
    data = std::move(w.b);
    return true;
}

// ---------------------------------------------------------------- .psd shapes: an outline filled with one colour

uint32_t be32(const std::vector<uint8_t>& b, size_t at) { return uint32_t{b[at]} << 24 | uint32_t{b[at + 1]} << 16 | uint32_t{b[at + 2]} << 8 | b[at + 3]; }

struct Outline {
    std::vector<Contour> paths;
    bool evenOdd = false;
    bool simple = true;     // paths and evenOdd say it all; else only `grey` does
    std::optional<Raster> grey;
    bool enabled = true;
};

void curveTo(Contour& c, Point p0, Point p1, Point p2, Point p3) {
    const float bend = std::hypot(p1.x - p0.x, p1.y - p0.y) + std::hypot(p2.x - p1.x, p2.y - p1.y) + std::hypot(p3.x - p2.x, p3.y - p2.y);
    const int n = p0 == p1 && p2 == p3 ? 1 : std::clamp(static_cast<int>(std::sqrt(bend) * 2), 4, 200);
    for (int i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n), u = 1 - t, a = u * u * u, b = 3 * u * u * t, d = 3 * u * t * t, e = t * t * t;
        c.push_back({a * p0.x + b * p1.x + d * p2.x + e * p3.x, a * p0.y + b * p1.y + d * p2.y + e * p3.y});
    }
}

std::optional<Outline> outlineOf(const psd::Layer& l, int w, int h) {
    const auto it = l.blocks.contains("vmsk") ? l.blocks.find("vmsk") : l.blocks.find("vsms");
    if (it == l.blocks.end() || it->second.size() < 8) return std::nullopt;
    const std::vector<uint8_t>& b = it->second;
    const uint32_t flags = be32(b, 4);
    Outline out;
    out.enabled = (flags & 4) == 0;
    struct Part { std::vector<Contour> paths; int how; };
    std::vector<Part> parts;
    bool startsFull = false;
    for (size_t at = 8; at + 26 <= b.size();) {
        const int kind = b[at] << 8 | b[at + 1];
        if (kind == 8) startsFull = (b[at + 2] | b[at + 3]) != 0;
        if (kind != 0 && kind != 3) { at += 26; continue; }
        const int count = b[at + 2] << 8 | b[at + 3], how = static_cast<int16_t>(b[at + 4] << 8 | b[at + 5]);
        at += 26;
        std::vector<std::array<Point, 3>> knots;
        for (int i = 0; i < count && at + 26 <= b.size(); ++i, at += 26) {
            std::array<Point, 3> k;  // before, on, after
            for (size_t p = 0; p < 3; ++p) {
                const auto fixed = [&](size_t q) { return static_cast<float>(static_cast<int32_t>(be32(b, at + 2 + p * 8 + q)) / 16777216.0); };
                k[p] = {fixed(4) * static_cast<float>(w), fixed(0) * static_cast<float>(h)};
            }
            knots.push_back(k);
        }
        if (knots.size() < 2) continue;
        Contour c{knots[0][1]};
        for (size_t i = 0; i < knots.size(); ++i) {
            const auto& from = knots[i];
            const auto& to = knots[(i + 1) % knots.size()];
            curveTo(c, from[1], from[2], to[0], to[1]);
        }
        c.pop_back();  // the first point again
        if (c.size() < 3) continue;
        if (how == -1 && !parts.empty()) parts.back().paths.push_back(std::move(c));
        else parts.push_back({{std::move(c)}, how == -1 ? 1 : how});
    }
    if (parts.empty() && !startsFull) return out.enabled ? std::optional(out) : std::nullopt;
    const bool plain = !startsFull && (flags & 1) == 0;
    if (plain && parts.size() == 1 && parts[0].how != 2) {
        out.paths = std::move(parts[0].paths);
        out.evenOdd = true;
        return out;
    }
    if (plain && std::ranges::all_of(parts, [](const Part& p) { return p.how == 1 && p.paths.size() == 1; })) {
        for (Part& p : parts) {  // all the same way round, so together they add up
            Contour& c = p.paths[0];
            double area = 0;
            for (size_t i = 0; i < c.size(); ++i) { const Point &q = c[i], &r = c[(i + 1) % c.size()]; area += double(q.x) * r.y - double(r.x) * q.y; }
            if (area < 0) std::ranges::reverse(c);
            out.paths.push_back(std::move(c));
        }
        return out;
    }
    const Rect page{0, 0, w, h};
    std::vector<uint8_t> sum(static_cast<size_t>(w) * h, startsFull || (!parts.empty() && parts[0].how == 2) ? uint8_t{255} : uint8_t{0});
    for (const Part& p : parts) {
        const std::vector<uint8_t> g = cover(p.paths, page, Rule::EvenOdd).read(page);
        for (size_t i = 0; i < sum.size(); ++i) {
            const int a = sum[i], n = g[i];
            sum[i] = static_cast<uint8_t>(p.how == 2 ? std::min(a, 255 - n) : p.how == 3 ? std::min(a, n) : p.how == 0 ? std::abs(a - n) : std::max(a, n));
        }
    }
    if (flags & 1)
        for (uint8_t& v : sum) v = static_cast<uint8_t>(255 - v);
    out.simple = false;
    out.grey.emplace(1);
    out.grey->write(page, sum.data());
    return out;
}

std::optional<Colour> colourIn(const Json& j) {
    const Json& c = j.at("Clr");
    if (!c.isObject() || !c.contains("Rd")) return std::nullopt;
    const auto v = [&](const char* k) { return static_cast<uint8_t>(std::lround(std::clamp(c.at(k).asNumber(), 0.0, 255.0))); };
    return Colour{v("Rd"), v("Grn"), v("Bl"), 255};
}
Json descriptorOf(const psd::Layer& l, const char* key, size_t skip) {
    const auto it = l.blocks.find(key);
    if (it == l.blocks.end() || it->second.size() <= skip) return {};
    auto d = psd::readDescriptor(std::span(it->second).subspan(skip));
    if (!d) return {};
    return std::move(*d);
}

// A layer that is a colour, inside an outline or over everything. False when it is something else.
bool shapeFromPsd(const psd::Layer& in, const std::shared_ptr<const Raster>& pixels, int w, int h, Layer& l) {
    std::optional<Colour> fill = colourIn(descriptorOf(in, "SoCo", 4));
    if (!fill) fill = colourIn(descriptorOf(in, "vscg", 8));
    if (!fill) {
        // A gradient or a pattern: the file has the pixels, or only says what they are.
        if (pixels) return false;
        Json how = descriptorOf(in, "GdFl", 4);
        if (!how.isObject()) how = descriptorOf(in, "PtFl", 4);
        if (!how.isObject()) how = descriptorOf(in, "vscg", 8);
        if (!how.contains("Grad") && !how.contains("Ptrn")) return false;
        const auto path = outlineOf(in, w, h);
        std::optional<Raster> body;
        if (path && path->enabled) body = path->simple ? cover(path->paths, {-w, -h, 3 * w, 3 * h}, path->evenOdd ? Rule::EvenOdd : Rule::NonZero) : *path->grey;
        const Rect box = body ? body->inked() : Rect{0, 0, w, h}, area = body ? box : Rect{0, 0, w, h};
        if (box.empty()) return false;
        Raster px(4);
        if (how.contains("Grad")) px = painted(gradientFromPsd(how), box, area);
        else if (const PatternPtr p = patternOf(how.at("Ptrn").at("Idnt").asString())) {
            const auto n = [&](const Json& j, const char* k, double d) { const double v = j.at(k).asNumber(d); return std::isfinite(v) ? v : d; };
            px = tiled(*p, area, box.x + n(how.at("phase"), "Hrzn", 0), box.y + n(how.at("phase"), "Vrtc", 0), static_cast<float>(n(how, "Scl", 100) / 100), static_cast<float>(n(how, "Angl", 0)));
        } else return false;
        if (body)
            px.edit(area, [&](const Rect& part, uint8_t* o, int stride) {
                std::vector<uint8_t> grey(static_cast<size_t>(part.w));
                for (int y = 0; y < part.h; ++y) {
                    body->readRow(part.x, part.y + y, part.w, grey.data());
                    for (int x = 0; x < part.w; ++x) { uint8_t& a = o[static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4 + 3]; a = static_cast<uint8_t>((a * grey[static_cast<size_t>(x)] + 127) / 255); }
                }
            });
        l.pixels = std::make_shared<const Raster>(std::move(px));
        l.x = l.y = 0;
        return true;
    }
    ShapeSpec s;
    s.fill = s.stroke = *fill;
    s.type = ShapeSpec::Type::Path;
    const auto path = outlineOf(in, w, h);
    if (path && path->enabled) {
        if (!path->simple) {
            if (pixels) return false;  // pixels it stays; the file has them
            auto px = std::make_shared<Raster>(4);
            paintThrough(*px, *path->grey, *fill, {});
            l.pixels = std::move(px);
            l.x = l.y = 0;
            return true;
        }
        s.path = path->paths;
        s.evenOdd = path->evenOdd;
    } else {
        s.path = {rectangle(0, 0, static_cast<float>(w), static_cast<float>(h))};
    }
    if (const Json k = descriptorOf(in, "vstk", 4); k.isObject()) {
        s.filled = k.at("fillEnabled").asBool(true);
        if (k.at("strokeEnabled").asBool(false)) {
            s.strokeWidth = static_cast<float>(std::clamp(k.at("strokeStyleLineWidth").asNumber(1), 0.0, 5000.0));
            const std::string side = k.at("strokeStyleLineAlignment").asString();
            s.side = side == "strokeStyleAlignInside" ? ShapeSpec::Side::Inside : side == "strokeStyleAlignOutside" ? ShapeSpec::Side::Outside : ShapeSpec::Side::Center;
            if (const auto c = colourIn(k.at("strokeStyleContent"))) s.stroke = *c;
        }
    }
    l.kind = Kind::Shape;
    if (!pixels) {
        l.pixels = std::make_shared<Raster>(shapePixels(s, {}));
        l.x = l.y = 0;
    } else {
        l.pixels = pixels;  // as the file drew it, until the shape is changed
    }
    l.shape = std::move(s);
    return true;
}

// ---------------------------------------------------------------- .psd

void addNote(std::vector<std::string>& notes, const std::string& n) {
    if (std::ranges::find(notes, n) == notes.end()) notes.push_back(n);
}

// A picture's rows into tiles, one row of tiles at a time.
bool rowsInto(Raster& r, int w, int h, const psd::Rows& rows, bool solid = false) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * static_cast<size_t>(std::min(h, Raster::kTile)) * static_cast<size_t>(r.channels()));
    for (int y = 0; y < h; y += Raster::kTile) {
        const int n = std::min(h - y, Raster::kTile);
        if (!rows(y, n, px.data())) return false;
        if (solid) for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
        r.write({0, y, w, n}, px.data());
    }
    return true;
}
// The other way, for a writer.
psd::Rows rowsFrom(std::shared_ptr<const Raster> from, const Rect& r) {
    return [from = std::move(from), r](int y, int rows, uint8_t* out) { from->read({r.x, r.y + y, r.w, rows}, out); return true; };
}

Result<Opened> openPsd(const std::string& path) {
    std::vector<std::shared_ptr<const Raster>> pixels, masks;  // by layer
    std::shared_ptr<const Raster> composite;
    const auto keep = [](std::vector<std::shared_ptr<const Raster>>& list, size_t i, std::shared_ptr<const Raster> r) {
        if (list.size() <= i) list.resize(i + 1);
        list[i] = std::move(r);
    };
    auto doc = psd::load(path, {
        [&](const psd::Document&, size_t i, int w, int h, const psd::Rows& rows) {
            auto r = std::make_shared<Raster>(4);
            if (!rowsInto(*r, w, h, rows)) return false;
            r->prune();
            keep(pixels, i, std::move(r));
            return true;
        },
        [&](const psd::Document& d, size_t i, const psd::Rows& rows) {
            const psd::Layer::Mask& m = d.layers[i].mask;
            auto r = std::make_shared<Raster>(1, m.outside);
            if (!rowsInto(*r, m.width, m.height, rows)) return false;
            keep(masks, i, std::move(r));
            return true;
        },
        [&](const psd::Document& d, const psd::Rows& rows) {
            if (!d.layers.empty()) return true;  // the layers say it all
            auto r = std::make_shared<Raster>(4);
            // Without layers a fourth channel is a saved selection, not transparency.
            if (!rowsInto(*r, d.width, d.height, rows, true)) return false;
            composite = std::move(r);
            return true;
        }});
    if (!doc) return doc.error();
    pixels.resize(doc->layers.size());
    for (psd::Document::Pattern& p : doc->patterns) keepPattern(std::make_shared<const Pattern>(Pattern{p.id, p.name, p.width, p.height, std::move(p.rgba)}));
    masks.resize(doc->layers.size());
    Opened out;
    out.state.width = doc->width;
    out.state.ppi = doc->ppi;
    for (const psd::Document::Guide& g : doc->guides) out.state.guides.push_back({g.vertical, g.at});
    out.state.height = doc->height;
    if (doc->depth == 16) addNote(out.notes, "The file is 16-bit; it was opened as 8-bit.");
    std::vector<std::string> missing;  // fonts
    std::vector<std::vector<Layer>> levels(1);  // the groups being read, innermost last
    for (size_t at = 0; at < doc->layers.size(); ++at) {
        const psd::Layer& in = doc->layers[at];
        using Group = psd::Layer::Group;
        if (in.group == Group::End) { levels.emplace_back(); continue; }
        Layer l;
        l.name = in.name;
        l.visible = in.visible;
        l.locked = in.locked;
        l.lockAlpha = in.lockAlpha;
        l.clipped = in.clipped;
        l.clipsTogether = in.clipsTogether;
        l.shapes = in.shapes;
        Blending b;
        for (size_t k = 0; k < 4; ++k) for (size_t i = 0; i < 4; ++i) { b.self[k][i] = in.ranges[k][i]; b.under[k][i] = in.ranges[k][4 + i]; }
        b.channels = in.channels;
        if (!b.plain()) l.blending = std::make_shared<const Blending>(b);
        l.background = in.background;
        l.knockout = in.knockout == psd::Layer::Knockout::Deep ? Node::Knockout::Deep : in.knockout == psd::Layer::Knockout::Shallow ? Node::Knockout::Shallow : Node::Knockout::None;
        l.opacity = in.opacity;
        l.fill = in.fill;
        l.blend = blendFromPsdKey(in.blendKey);
        bool outlined = in.isGroupMarker || !in.adjustKey.empty();  // its outline only hides parts of it
        if (in.isGroupMarker) {
            if (levels.size() < 2) continue;  // closes a group that never began
            l.kind = Kind::Group;
            l.open = in.group == Group::Open;
            l.children = std::move(levels.back());
            levels.pop_back();
        } else {
            if (l.blend == Blend::PassThrough) l.blend = Blend::Normal;
            l.x = in.left;
            l.y = in.top;
            if (!in.adjustKey.empty()) {
                const auto newer = in.blocks.find("CgEd");  // says brightness and contrast with more than the old block can
                if (Adjustment a; (in.adjustKey == "brit" && newer != in.blocks.end() && adjustFromPsd("CgEd", newer->second, a)) || adjustFromPsd(in.adjustKey, in.adjustData, a = {})) {
                    l.kind = Kind::Adjustment;
                    l.adjust = std::move(a);
                } else {
                    addNote(out.notes, "\"" + in.name + "\" uses an adjustment that is not supported yet; it was left without effect.");
                }
            }
            if (const auto words = in.blocks.find("TySh"); l.kind == Kind::Pixel && words != in.blocks.end()) {
                if (textFromPsd(words->second, doc->ppi, l.text, l.at, missing)) { l.kind = Kind::Text; l.pixels = pixels[at] ? pixels[at] : std::make_shared<const Raster>(4); }  // as the file drew it, until it is written in
                else addNote(out.notes, "\"" + in.name + "\" holds text that could not be read; it was opened as pixels.");
            }
            if (l.kind == Kind::Pixel && !shapeFromPsd(in, pixels[at], doc->width, doc->height, l)) {
                l.pixels = pixels[at] ? pixels[at] : std::make_shared<const Raster>(4);
                // What a colour fills already has its outline's shape in the pixels.
                outlined = std::ranges::none_of(std::array{"SoCo", "vscg", "GdFl", "PtFl"}, [&](const char* k) { return in.blocks.contains(k); });
            }
        }
        if (in.mask.present) {
            LayerMask m;
            m.grey = masks[at] ? masks[at] : std::make_shared<const Raster>(1, in.mask.outside);
            m.x = in.mask.left;
            m.y = in.mask.top;
            m.enabled = in.mask.enabled;
            m.linked = in.mask.linked;
            m.density = in.mask.density;
            m.feather = in.mask.feather;
            l.mask = std::move(m);
        }
        if (outlined)
            if (const auto path = outlineOf(in, doc->width, doc->height); path && path->enabled) {
                Raster g = path->simple ? cover(path->paths, {-doc->width, -doc->height, 3 * doc->width, 3 * doc->height}, path->evenOdd ? Rule::EvenOdd : Rule::NonZero) : *path->grey;
                if (in.mask.outlineFeather > 0) g = feathered(g, in.mask.outlineFeather);
                if (const float d = in.mask.outlineDensity; d < 1) {
                    Raster faded(1, static_cast<uint8_t>(std::lround(255 - d * (255 - g.outside()))));
                    faded.edit(g.tiles(), [&](const Rect& part, uint8_t* p, int stride) {
                        for (int y = 0; y < part.h; ++y) {
                            g.readRow(part.x, part.y + y, part.w, p + static_cast<size_t>(y) * stride);
                            for (int x = 0; x < part.w; ++x) { uint8_t& v = p[static_cast<size_t>(y) * stride + x]; v = static_cast<uint8_t>(std::lround(255 - d * (255 - v))); }
                        }
                    });
                    g = std::move(faded);
                }
                LayerMask m;
                m.grey = std::make_shared<const Raster>(std::move(g));
                (l.mask ? l.outline : l.mask) = std::move(m);
                addNote(out.notes, "Vector masks were opened as pixel masks.");
            }
        if (l.kind != Kind::Adjustment) {
            const auto fx = in.blocks.contains("lmfx") ? in.blocks.find("lmfx") : in.blocks.contains("lfxs") ? in.blocks.find("lfxs") : in.blocks.find("lfx2");
            if (fx != in.blocks.end()) {
                // Patterns linked to a layer begin at its reference point, or at its corner.
                const Point at0 = in.isGroupMarker ? Point{} : Point{static_cast<float>(l.x), static_cast<float>(l.y)};
                Point corner{static_cast<float>(in.left) - at0.x, static_cast<float>(in.top) - at0.y};
                if (const auto ref = in.blocks.find("fxrp"); ref != in.blocks.end() && ref->second.size() >= 16) {
                    const auto real = [&](size_t from) { return std::bit_cast<double>(uint64_t{be32(ref->second, from)} << 32 | be32(ref->second, from + 4)); };
                    if (std::isfinite(real(0)) && std::isfinite(real(8))) corner = {static_cast<float>(real(0)) - at0.x, static_cast<float>(real(8)) - at0.y};
                }
                Effects e = effectsFromPsd(fx->second, static_cast<float>(doc->lightAngle), static_cast<float>(doc->lightAltitude), out.notes, corner, {static_cast<float>(-at0.x), static_cast<float>(-at0.y)});
                if (const auto g = in.blocks.find("infx"); g != in.blocks.end() && !g->second.empty()) e.asGroup = g->second[0] != 0;
                if (!e.list.empty()) l.effects = std::make_shared<const Effects>(std::move(e));
            }
        }
        levels.back().push_back(std::move(l));
    }
    // Groups the file never closed: their layers stay, outside.
    while (levels.size() > 1) {
        auto lost = std::move(levels.back());
        levels.pop_back();
        std::ranges::move(lost, std::back_inserter(levels.back()));
    }
    if (!missing.empty()) {
        std::string all;
        for (const std::string& f : missing) all += (all.empty() ? "" : ", ") + f;
        addNote(out.notes, "Fonts that are not installed: " + all + ". The text looks as it did until it is changed.");
    }
    out.state.layers = std::move(levels.front());
    if (out.state.layers.empty()) {
        if (!composite) return makeError("the file holds no picture");
        Layer l;
        l.name = "Background";
        l.pixels = std::move(composite);
        out.state.layers.push_back(std::move(l));
    }
    return out;
}

Result<std::vector<std::string>> savePsd(const Document& doc, const std::string& path) {
    psd::Document out;
    out.width = doc.width();
    out.ppi = doc.state().ppi;
    for (const Guide& g : doc.state().guides) out.guides.push_back({g.vertical, g.at});
    out.height = doc.height();
    std::vector<std::string> notes;
    const auto uses = [&](const std::string& id) {
        if (id.empty() || std::ranges::any_of(out.patterns, [&](const auto& p) { return p.id == id; })) return;
        if (const PatternPtr p = patternOf(id)) out.patterns.push_back({p->id, p->name, p->width, p->height, p->rgba});
    };
    const auto list = [&](const auto& self, const std::vector<Layer>& layers) -> void {
        for (const Layer& l : layers) {
            psd::Layer p;
            p.name = l.name;
            p.visible = l.visible;
            p.locked = l.locked;
            p.lockAlpha = l.lockAlpha;
            p.clipped = l.clipped;
            p.clipsTogether = l.clipsTogether;
            p.opacity = l.opacity;
            p.fill = l.fill;
            p.blendKey = std::string(blendPsdKey(l.blend));
            if (l.kind == Kind::Group) {
                psd::Layer floor;
                floor.name = "</Layer group>";
                floor.isGroupMarker = true;
                floor.group = psd::Layer::Group::End;
                out.layers.push_back(std::move(floor));
                self(self, l.children);
                p.isGroupMarker = true;
                p.group = l.open ? psd::Layer::Group::Open : psd::Layer::Group::Closed;
            } else if (l.kind == Kind::Adjustment) {
                if (!adjustToPsd(l.adjust, p.adjustKey, p.adjustData)) {
                    addNote(notes, "\"" + l.name + "\" has no equal in .psd and was saved as an empty layer. Save as .ftd to keep it.");
                }
                if (l.adjust.type == "brightness" && l.adjust.value("legacy") < 0.5) p.blocks["CgEd"] = newBrightness(l.adjust);
            } else if (l.pixels) {
                if (l.kind == Kind::Smart) addNote(notes, "Smart objects were saved as pixels. Save as .ftd to keep what they hold and their filters.");
                if (l.kind == Kind::Shape) addNote(notes, "Shapes were saved as pixels. Save as .ftd to keep them editable.");
                if (l.kind == Kind::Text) p.blocks["TySh"] = textToPsd(l.text, l.at);
                const Rect r = l.pixels->inked();
                if (!r.empty()) {
                    p.width = r.w;
                    p.height = r.h;
                    p.rows = rowsFrom(l.pixels, r);
                    p.left = l.x + r.x;
                    p.top = l.y + r.y;
                }
            }
            if (l.effects && !l.effects->list.empty()) {
                std::string key;
                std::vector<uint8_t> block = effectsToPsd(*l.effects, key);
                for (const Effect& e : l.effects->list) uses(e.pattern);
                if (l.kind == Kind::Group) key = "lfxs";
                p.blocks[key] = std::move(block);
                p.blocks["infx"] = {static_cast<uint8_t>(l.effects->asGroup), 0, 0, 0};
            }
            p.shapes = l.shapes;
            if (l.blending) {
                for (size_t k = 0; k < 4; ++k) for (size_t i = 0; i < 4; ++i) { p.ranges[k][i] = l.blending->self[k][i]; p.ranges[k][4 + i] = l.blending->under[k][i]; }
                p.channels = l.blending->channels;
            }
            p.knockout = l.knockout == Node::Knockout::Deep ? psd::Layer::Knockout::Deep : l.knockout == Node::Knockout::Shallow ? psd::Layer::Knockout::Shallow : psd::Layer::Knockout::None;
            std::optional<LayerMask> mask = l.mask;
            if (l.outline && l.outline->enabled) {  // the file gets the two as one, as they look
                const LayerMask& o = *l.outline;
                if (!mask || !mask->enabled) mask = o;
                else {
                    const Raster &a = *mask->seen(), &b = *o.seen();
                    const auto much = [](float d, uint8_t v) { return 1 - d + d * static_cast<float>(v) / 255; };
                    Raster both(1, static_cast<uint8_t>(std::lround(255 * much(mask->density, a.outside()) * much(o.density, b.outside()))));
                    const auto at = [](Rect r, const LayerMask& m) { r.x += m.x; r.y += m.y; return r; };
                    both.edit(unite(at(a.tiles(), *mask), at(b.tiles(), o)), [&](const Rect& part, uint8_t* to, int stride) {
                        std::vector<uint8_t> x(static_cast<size_t>(part.w)), y(x.size());
                        for (int row = 0; row < part.h; ++row) {
                            a.readRow(part.x - mask->x, part.y + row - mask->y, part.w, x.data());
                            b.readRow(part.x - o.x, part.y + row - o.y, part.w, y.data());
                            for (size_t i = 0; i < x.size(); ++i) to[static_cast<size_t>(row) * stride + i] = static_cast<uint8_t>(std::lround(255 * much(mask->density, x[i]) * much(o.density, y[i])));
                        }
                    });
                    LayerMask one;
                    one.grey = std::make_shared<const Raster>(std::move(both));
                    one.linked = mask->linked;
                    mask = std::move(one);
                }
                addNote(notes, "A layer's vector mask and its layer mask were saved as one.");
            }
            if (mask) {
                const Rect r = mask->grey->inked();
                p.mask.present = true;
                p.mask.outside = mask->grey->outside();
                p.mask.enabled = mask->enabled;
                p.mask.linked = mask->linked;
                p.mask.left = mask->x + r.x;
                p.mask.top = mask->y + r.y;
                p.mask.width = r.w;
                p.mask.height = r.h;
                p.mask.rows = rowsFrom(mask->grey, r);
                p.mask.density = mask->density;
                p.mask.feather = mask->feather;
            }
            out.layers.push_back(std::move(p));
        }
    };
    list(list, doc.state().layers);
    const std::vector<Node> nodes = nodesOf(doc.state().layers);
    out.compositeRows = [&nodes, w = out.width](int y, int rows, uint8_t* px) { flatten(nodes, {0, y, w, rows}, px); return true; };
    if (auto r = psd::save(path, out); !r) return r.error();
    return notes;
}

} // namespace

// ---------------------------------------------------------------- any file

Result<Opened> openFile(const std::string& path) {
    const std::string e = extensionOf(path);
    if (e == ".ftd") return openFtd(path);
    if (e == ".psd" || e == ".psb") return openPsd(path);
    if (isCameraFile(path)) {  // as the Raw window opens it, with nothing changed there
        auto from = openCamera(path);
        if (!from) return from.error();
        const Rect a = from->area();
        Raw raw;
        raw.set("sharpen", kRawSharpen);
        raw.set("colourNoise", kRawColourNoise);
        auto ink = std::make_shared<Raster>();
        ink->write(a, develop(raw, *from, {0, 0, 1, a.w, a.h}).data());
        Opened out;
        out.state.width = a.w;
        out.state.height = a.h;
        Layer l;
        l.name = stemOf(path);
        l.pixels = std::move(ink);
        out.state.layers.push_back(std::move(l));
        return out;
    }
    auto reader = openMediaReader(path);
    if (!reader) return reader.error();
    auto frame = (*reader)->videoFrame(Rational(0, 1));
    if (!frame) return frame.error();
    Opened out;
    out.state.width = (*frame)->width();
    out.state.height = (*frame)->height();
    Layer l;
    l.name = stemOf(path);
    l.pixels = rasterOf(**frame);
    out.state.layers.push_back(std::move(l));
    return out;
}

Result<std::vector<std::string>> saveFile(const Document& doc, const std::string& path, const SaveOptions& options) {
    const std::string e = extensionOf(path);
    if (e == ".ftd") {
        if (auto r = saveFtd(doc, path); !r) return r.error();
        return std::vector<std::string>{};
    }
    if (e == ".psd") return savePsd(doc, path);
    if (e == ".psb") return makeError("saving .psb is not available yet; save as .ftd or .psd");
    std::vector<uint8_t> px = doc.flat(doc.area());
    if (e == ".jpg" || e == ".jpeg")  // no transparency there: clear becomes white
        for (size_t i = 0; i < px.size(); i += 4) {
            const int a = px[i + 3];
            for (size_t c = 0; c < 3; ++c) px[i + c] = static_cast<uint8_t>((px[i + c] * a + 255 * (255 - a) + 127) / 255);
            px[i + 3] = 255;
        }
    ImageWriteOptions o;
    o.quality = std::clamp(options.quality, 1, 100);
    if (auto r = writeImage(Image::fromRGBA8(px.data(), doc.width(), doc.height(), doc.width() * 4), path, o); !r) return r.error();
    return std::vector<std::string>{};
}

TextPainter engineText() {
    return [](const TextSpec& spec, float scale) { return textRaster(spec, scale); };
}

} // namespace qd::photo
