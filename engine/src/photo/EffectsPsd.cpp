#include "qd/photo/EffectsPsd.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/Json.h"
#include "qd/interop/PsdDescriptor.h"
#include "qd/photo/Pattern.h"

namespace qd::photo {
namespace {

using Type = Effect::Type;

constexpr std::array<std::pair<std::string_view, Blend>, 27> kModes{{
    {"Nrml", Blend::Normal}, {"Dslv", Blend::Dissolve}, {"Drkn", Blend::Darken}, {"Mltp", Blend::Multiply}, {"CBrn", Blend::ColorBurn}, {"linearBurn", Blend::LinearBurn}, {"darkerColor", Blend::DarkerColor},
    {"Lghn", Blend::Lighten}, {"Scrn", Blend::Screen}, {"CDdg", Blend::ColorDodge}, {"linearDodge", Blend::LinearDodge}, {"lighterColor", Blend::LighterColor}, {"Ovrl", Blend::Overlay}, {"SftL", Blend::SoftLight},
    {"HrdL", Blend::HardLight}, {"vividLight", Blend::VividLight}, {"linearLight", Blend::LinearLight}, {"pinLight", Blend::PinLight}, {"hardMix", Blend::HardMix}, {"Dfrn", Blend::Difference}, {"Xclu", Blend::Exclusion},
    {"blendSubtraction", Blend::Subtract}, {"blendDivide", Blend::Divide}, {"H", Blend::Hue}, {"Strt", Blend::Saturation}, {"Clr", Blend::Color}, {"Lmns", Blend::Luminosity}}};
Blend modeOf(const std::string& s) {
    const auto it = std::ranges::find(kModes, std::string_view(s), [](const auto& m) { return m.first; });
    if (it != kModes.end()) return it->second;
    // Newer files spell the old ones out.
    constexpr std::array<std::pair<std::string_view, Blend>, 16> kLong{{{"dissolve", Blend::Dissolve}, {"darken", Blend::Darken}, {"multiply", Blend::Multiply}, {"colorBurn", Blend::ColorBurn}, {"lighten", Blend::Lighten}, {"screen", Blend::Screen},
        {"colorDodge", Blend::ColorDodge}, {"overlay", Blend::Overlay}, {"softLight", Blend::SoftLight}, {"hardLight", Blend::HardLight}, {"difference", Blend::Difference}, {"exclusion", Blend::Exclusion}, {"hue", Blend::Hue},
        {"saturation", Blend::Saturation}, {"color", Blend::Color}, {"luminosity", Blend::Luminosity}}};
    const auto l = std::ranges::find(kLong, std::string_view(s), [](const auto& m) { return m.first; });
    return l == kLong.end() ? Blend::Normal : l->second;
}
std::string modeName(Blend b) {
    const auto it = std::ranges::find(kModes, b, [](const auto& m) { return m.second; });
    return std::string(it == kModes.end() ? "Nrml" : it->first);
}

struct Names { Type type; const char *key, *many, *cls; };
constexpr std::array<Names, 10> kEffects{{{Type::DropShadow, "DrSh", "dropShadowMulti", "DrSh"}, {Type::InnerShadow, "IrSh", "innerShadowMulti", "IrSh"}, {Type::OuterGlow, "OrGl", "", "OrGl"}, {Type::InnerGlow, "IrGl", "", "IrGl"},
                                         {Type::Bevel, "ebbl", "", "ebbl"}, {Type::Satin, "ChFX", "", "ChFX"}, {Type::ColourOverlay, "SoFi", "solidFillMulti", "SoFi"}, {Type::GradientOverlay, "GrFl", "gradientFillMulti", "GrFl"}, {Type::PatternOverlay, "patternFill", "", "patternFill"}, {Type::Stroke, "FrFX", "frameFXMulti", "FrFX"}}};

void note(std::vector<std::string>& notes, const char* s) {
    if (std::ranges::find(notes, s) == notes.end()) notes.emplace_back(s);
}
float number(const Json& j, const char* k, double d, double lo, double hi) {
    const double v = j.at(k).asNumber(d);
    return static_cast<float>(std::clamp(std::isfinite(v) ? v : d, lo, hi));
}
bool colourOf(const Json& c, Colour& out) {
    const auto v = [&](const char* k, double top) { return static_cast<uint8_t>(std::lround(std::clamp(c.at(k).asNumber() * 255 / top, 0.0, 255.0))); };
    if (!c.isObject()) return false;
    if (c.contains("Rd")) out = {v("Rd", 255), v("Grn", 255), v("Bl", 255), 255};
    else if (c.contains("Gry")) { const auto g = static_cast<uint8_t>(255 - v("Gry", 100)); out = {g, g, g, 255}; }
    else return false;
    return true;
}
GradientFill gradientOf(const Json& e, std::vector<std::string>& notes, bool fill = false) {
    GradientFill g;
    const std::string t = e.at("Type").asString();
    using S = GradientFill::Style;
    g.style = t == "Rdl" ? S::Radial : t == "Angl" ? S::Angle : t == "Rflc" ? S::Reflected : t == "Dmnd" ? S::Diamond : S::Linear;
    g.angle = number(e, "Angl", 90, -360, 360);
    g.scale = number(e, "Scl", 100, 1, 1000) / 100;
    g.reverse = e.at("Rvrs").asBool();
    g.right = number(e.at("Ofst"), "Hrzn", 0, -1000, 1000) / 100;
    g.down = number(e.at("Ofst"), "Vrtc", 0, -1000, 1000) / 100;
    using M = GradientFill::Method;
    // An overlay says how colours mix under one name and a stroke or a fill under another. Without either: the classic way.
    const Json& how = fill || e.contains("PntT") ? e.at("gradientsInterpolationMethod") : e.at("gs99");
    const std::string m = how.isString() ? how.asString() : "Gcls";
    g.method = m == "Gcls" ? M::Classic : m == "Perc" ? M::Perceptual : m == "Lnr" ? M::Linear : m == "Smoo" ? M::Smooth : M::Plain;
    const Json& d = e.at("Grad");
    g.smoothness = number(d, "Intr", 4096, 0, 4096) / 4096;
    if (!d.at("Clrs").isArray()) { note(notes, "A gradient made of noise was opened as black to white."); return g; }
    // A stop stands at 0..4096; between two, the middle may be moved, which a third stop there says as well.
    const auto stops = [](const Json& list, auto&& value, auto&& between) {
        std::vector<std::pair<float, decltype(value(list))>> out;
        for (const Json& s : list.asArray()) {
            if (out.size() >= 100) break;
            const float at = number(s, "Lctn", 0, 0, 4096) / 4096, mid = number(s, "Mdpn", 50, 0, 100) / 100;
            const auto v = value(s);
            if (!out.empty() && std::fabs(mid - 0.5f) > 0.01f) out.emplace_back(out.back().first + (at - out.back().first) * mid, between(out.back().second, v));
            out.emplace_back(at, v);
        }
        return out;
    };
    using Rgb8 = std::array<uint8_t, 3>;
    auto colours = stops(d.at("Clrs"), [](const Json& s) { Colour c{0, 0, 0, 255}; (void)colourOf(s.at("Clr"), c); return Rgb8{c[0], c[1], c[2]}; },
                         [](const Rgb8& a, const Rgb8& b) { return Rgb8{static_cast<uint8_t>((a[0] + b[0]) / 2), static_cast<uint8_t>((a[1] + b[1]) / 2), static_cast<uint8_t>((a[2] + b[2]) / 2)}; });
    if (!colours.empty()) g.colours = std::move(colours);
    if (d.at("Trns").isArray())
        if (auto a = stops(d.at("Trns"), [](const Json& s) { return number(s, "Opct", 100, 0, 100) / 100; }, [](float x, float y) { return (x + y) / 2; }); !a.empty()) g.alphas = std::move(a);
    return g;
}
bool straight(const Json& contour) {  // two points, corner to corner
    if (!contour.isObject() || !contour.at("Crv").isArray()) return true;
    for (const Json& p : contour.at("Crv").asArray())
        if (std::fabs(p.at("Hrzn").asNumber() - p.at("Vrtc").asNumber()) > 1) return false;
    return true;
}

void patternIn(const Json& e, bool linked, Point corner, Point page, std::vector<std::string>& notes, Effect& k) {
    k.pattern = e.at("Ptrn").at("Idnt").asString();
    if (!patternOf(k.pattern)) note(notes, "A pattern of the layer effects is not in the file.");
    k.patternScale = number(e, "Scl", 100, 1, 1000) / 100;
    k.patternAngle = number(e, "Angl", 0, -360, 360);
    const Point from = linked ? corner : page;
    k.patternX = from.x + number(e.at("phase"), "Hrzn", 0, -1e6, 1e6);
    k.patternY = from.y + number(e.at("phase"), "Vrtc", 0, -1e6, 1e6);
}

Effect effectIn(Type t, const Json& e, float light, float altitude, std::vector<std::string>& notes, Point corner, Point page) {
    Effect k;
    k.type = t;
    k.on = e.at("enab").asBool(true);
    k.blend = modeOf(e.at("Md").asString());
    k.opacity = number(e, "Opct", 100, 0, 100) / 100;
    (void)colourOf(e.at("Clr"), k.colour);
    k.angle = e.at("uglg").asBool() ? light : number(e, "lagl", 120, -360, 360);
    k.distance = number(e, "Dstn", 0, 0, 30000);
    k.size = number(e, t == Type::Stroke ? "Sz" : "blur", 0, 0, 250);
    k.spread = number(e, "Ckmt", 0, 0, 100) / 100;
    k.knocksOut = e.at("layerConceals").asBool(true);
    if (!straight(e.at("TrnS")) || !straight(e.at("MpgS"))) note(notes, "Curved contours of layer effects were opened as straight ones.");
    if (number(e, "Nose", 0, 0, 100) > 0 || number(e, "ShdN", 0, 0, 100) > 0) note(notes, "Noise in layer effects is not drawn yet.");
    if (t == Type::OuterGlow || t == Type::InnerGlow) {
        k.range = number(e, "Inpr", 50, 1, 100) / 100;
        k.fromCentre = e.at("glwS").asString() == "SrcC";
        if (e.contains("Grad")) {  // the colour next to the edge stands for all of it
            note(notes, "Glows with a gradient were opened with one colour.");
            const auto c = gradientOf(e, notes).colours.front().second;
            k.colour = {c[0], c[1], c[2], 255};
        }
    }
    if (t == Type::Satin) k.invert = e.at("Invr").asBool();
    if (t == Type::GradientOverlay) k.gradient = gradientOf(e, notes);
    if (t == Type::PatternOverlay) patternIn(e, e.at("Algn").asBool(true), corner, page, notes, k);
    if (t == Type::Stroke) {
        const std::string side = e.at("Styl").asString(), paint = e.at("PntT").asString();
        k.side = side == "InsF" ? Effect::Side::Inside : side == "CtrF" ? Effect::Side::Center : Effect::Side::Outside;
        if (paint == "GrFl") { k.useGradient = true; k.gradient = gradientOf(e, notes); }
        if (paint == "Ptrn") patternIn(e, e.at("Lnkd").asBool(true), corner, page, notes, k);
    }
    if (t == Type::Bevel) {
        k.blend = modeOf(e.at("hglM").asString());
        (void)colourOf(e.at("hglC"), k.colour);
        k.opacity = number(e, "hglO", 75, 0, 100) / 100;
        k.shadeBlend = modeOf(e.at("sdwM").asString());
        (void)colourOf(e.at("sdwC"), k.shade);
        k.shadeOpacity = number(e, "sdwO", 75, 0, 100) / 100;
        k.altitude = e.at("uglg").asBool() ? altitude : number(e, "Lald", 30, 0, 90);
        k.depth = number(e, "srgR", 100, 1, 1000) / 100;
        k.soften = number(e, "Sftn", 0, 0, 16);
        k.up = e.at("bvlD").asString() != "Out";
        k.hard = e.at("bvlT").asString() == "PrBL";
        if (e.at("bvlS").asString() != "InrB") note(notes, "Bevels outside the shape were opened as inner ones.");
        if (e.at("useShape").asBool() || e.at("useTexture").asBool()) note(notes, "Bevel contours and textures are not drawn yet.");
    }
    return k;
}

// ---- writing: the same named, typed values

class Out {
public:
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u32(uint32_t v) { for (int s = 24; s >= 0; s -= 8) u8(static_cast<uint8_t>(v >> s)); }
    void raw(std::string_view s) { b.insert(b.end(), s.begin(), s.end()); }
    void f64(double v) { const auto n = std::bit_cast<uint64_t>(v); u32(static_cast<uint32_t>(n >> 32)); u32(static_cast<uint32_t>(n)); }
    void key(std::string k) {  // up to four letters are padded and need no length
        if (k.size() <= 4) { k.resize(4, ' '); u32(0); } else u32(static_cast<uint32_t>(k.size()));
        raw(k);
    }
    void text(std::string_view ascii) {
        u32(static_cast<uint32_t>(ascii.size()) + 1);
        for (const char c : ascii) { u8(0); u8(static_cast<uint8_t>(c)); }
        u8(0); u8(0);
    }
    void open(const std::string& cls, uint32_t items) { text(""); key(cls); u32(items); }
    void object(const char* k, const std::string& cls, uint32_t items) { key(k); raw("Objc"); open(cls, items); }
    void list(const char* k, uint32_t items) { key(k); raw("VlLs"); u32(items); }
    void item(const std::string& cls, uint32_t items) { raw("Objc"); open(cls, items); }
    void flag(const char* k, bool v) { key(k); raw("bool"); u8(v); }
    void real(const char* k, double v) { key(k); raw("doub"); f64(v); }
    void whole(const char* k, int v) { key(k); raw("long"); u32(static_cast<uint32_t>(v)); }
    void unit(const char* k, const char* u, double v) { key(k); raw("UntF"); raw(u); f64(v); }
    void choice(const char* k, const char* type, const std::string& v) { key(k); raw("enum"); key(type); key(v); }
    void words(const char* k, std::string_view v) { key(k); raw("TEXT"); text(v); }
    void colour(const char* k, const Colour& c) { object(k, "RGBC", 3); real("Rd", c[0]); real("Grn", c[1]); real("Bl", c[2]); }
    void contour(const char* k) {
        object(k, "ShpC", 2);
        words("Nm", "Linear");
        list("Crv", 2);
        for (const double v : {0.0, 255.0}) { item("CrPt", 2); real("Hrzn", v); real("Vrtc", v); }
    }
};

void gradientOut(Out& o, const GradientFill& g) {
    o.object("Grad", "Grdn", 5);
    o.words("Nm", "Custom");
    o.choice("GrdF", "GrdF", "CstS");
    o.real("Intr", g.smoothness * 4096);
    o.list("Clrs", static_cast<uint32_t>(g.colours.size()));
    for (const auto& [t, c] : g.colours) { o.item("Clrt", 4); o.colour("Clr", {c[0], c[1], c[2], 255}); o.choice("Type", "Clry", "UsrS"); o.whole("Lctn", static_cast<int>(std::lround(t * 4096))); o.whole("Mdpn", 50); }
    o.list("Trns", static_cast<uint32_t>(g.alphas.size()));
    for (const auto& [t, a] : g.alphas) { o.item("TrnS", 3); o.unit("Opct", "#Prc", a * 100); o.whole("Lctn", static_cast<int>(std::lround(t * 4096))); o.whole("Mdpn", 50); }
}
constexpr std::array<const char*, 5> kStyles{"Lnr", "Rdl", "Angl", "Rflc", "Dmnd"};

// The values of one effect; `count` first says how many there will be.
void effectOut(Out& o, const Effect& e, const std::string& cls, const char* key) {
    Out in;
    uint32_t n = 0;
    const auto add = [&](auto&& fn) { fn(); ++n; };
    const auto colour = [&](const char* k, const Colour& c) { add([&] { in.colour(k, c); }); };
    const auto flag = [&](const char* k, bool v) { add([&] { in.flag(k, v); }); };
    const auto unit = [&](const char* k, const char* u, double v) { add([&] { in.unit(k, u, v); }); };
    const auto mode = [&](const char* k, Blend b) { add([&] { in.choice(k, "BlnM", modeName(b)); }); };
    const auto pick = [&](const char* k, const char* t, const char* v) { add([&] { in.choice(k, t, v); }); };
    flag("enab", e.on); flag("present", true); flag("showInDialog", true);
    switch (e.type) {
        case Type::DropShadow:
        case Type::InnerShadow:
            mode("Md", e.blend); colour("Clr", e.colour); unit("Opct", "#Prc", e.opacity * 100); flag("uglg", false); unit("lagl", "#Ang", e.angle);
            unit("Dstn", "#Pxl", e.distance); unit("Ckmt", "#Pxl", e.spread * 100); unit("blur", "#Pxl", e.size); unit("Nose", "#Prc", 0); flag("AntA", false);
            add([&] { in.contour("TrnS"); });
            if (e.type == Type::DropShadow) flag("layerConceals", e.knocksOut);
            break;
        case Type::OuterGlow:
        case Type::InnerGlow:
            mode("Md", e.blend); colour("Clr", e.colour); unit("Opct", "#Prc", e.opacity * 100); pick("GlwT", "BETE", "SfBL"); unit("Ckmt", "#Pxl", e.spread * 100); unit("blur", "#Pxl", e.size);
            if (e.type == Type::InnerGlow) pick("glwS", "IGSr", e.fromCentre ? "SrcC" : "SrcE");
            unit("Nose", "#Prc", 0); unit("ShdN", "#Prc", 0); flag("AntA", false);
            add([&] { in.contour("TrnS"); });
            unit("Inpr", "#Prc", e.range * 100);
            break;
        case Type::Bevel:
            mode("hglM", e.blend); colour("hglC", e.colour); unit("hglO", "#Prc", e.opacity * 100); mode("sdwM", e.shadeBlend); colour("sdwC", e.shade); unit("sdwO", "#Prc", e.shadeOpacity * 100);
            pick("bvlT", "bvlT", e.hard ? "PrBL" : "SfBL"); pick("bvlS", "BESl", "InrB"); flag("uglg", false); unit("lagl", "#Ang", e.angle); unit("Lald", "#Ang", e.altitude); unit("srgR", "#Prc", e.depth * 100);
            unit("blur", "#Pxl", e.size); pick("bvlD", "BESs", e.up ? "In" : "Out");
            add([&] { in.contour("TrnS"); });
            flag("antialiasGloss", false); unit("Sftn", "#Pxl", e.soften); flag("useShape", false); flag("useTexture", false);
            break;
        case Type::Satin:
            mode("Md", e.blend); colour("Clr", e.colour); flag("AntA", false); flag("Invr", e.invert); unit("Opct", "#Prc", e.opacity * 100); unit("lagl", "#Ang", e.angle); unit("Dstn", "#Pxl", e.distance); unit("blur", "#Pxl", e.size);
            add([&] { in.contour("MpgS"); });
            break;
        case Type::ColourOverlay: mode("Md", e.blend); unit("Opct", "#Prc", e.opacity * 100); colour("Clr", e.colour); break;
        case Type::GradientOverlay:
        case Type::Stroke: {
            const bool stroke = e.type == Type::Stroke;
            if (stroke) { pick("Styl", "FStl", e.side == Effect::Side::Inside ? "InsF" : e.side == Effect::Side::Center ? "CtrF" : "OutF"); pick("PntT", "FrFl", e.useGradient ? "GrFl" : "SClr"); }
            mode("Md", e.blend); unit("Opct", "#Prc", e.opacity * 100);
            if (stroke) { unit("Sz", "#Pxl", e.size); colour("Clr", e.colour); }
            if (stroke && !e.useGradient) break;
            add([&] { gradientOut(in, e.gradient); });
            unit("Angl", "#Ang", e.gradient.angle); pick("Type", "GrdT", kStyles[static_cast<size_t>(e.gradient.style)]); flag("Rvrs", e.gradient.reverse); flag("Dthr", false); flag("Algn", true); unit("Scl", "#Prc", e.gradient.scale * 100);
            pick(stroke ? "gradientsInterpolationMethod" : "gs99", "gradientInterpolationMethodType", std::array{"Gcls", "Perc", "Lnr", "Smoo", "Gcls"}[static_cast<size_t>(e.gradient.method)]);
            add([&] { in.object("Ofst", "Pnt", 2); in.unit("Hrzn", "#Prc", e.gradient.right * 100); in.unit("Vrtc", "#Prc", e.gradient.down * 100); });
            break;
        }
        case Type::PatternOverlay:
            mode("Md", e.blend); unit("Opct", "#Prc", e.opacity * 100);
            add([&] { const PatternPtr p = patternOf(e.pattern); in.object("Ptrn", "Ptrn", 2); in.words("Nm", p ? p->name : ""); in.words("Idnt", e.pattern); });
            unit("Angl", "#Ang", e.patternAngle); unit("Scl", "#Prc", e.patternScale * 100); flag("Algn", true);
            add([&] { in.object("phase", "Pnt", 2); in.real("Hrzn", e.patternX); in.real("Vrtc", e.patternY); });
            break;
        case Type::Count: break;
    }
    if (key) o.object(key, cls, n); else o.item(cls, n);
    o.b.insert(o.b.end(), in.b.begin(), in.b.end());
}

} // namespace

GradientFill gradientFromPsd(const Json& fill) { std::vector<std::string> notes; return gradientOf(fill, notes, true); }

Effects effectsFromPsd(std::span<const uint8_t> block, float lightAngle, float lightAltitude, std::vector<std::string>& notes, Point corner, Point page) {
    Effects out;
    if (block.size() < 8) return out;
    const auto d = psd::readDescriptor(block.subspan(8));  // a version, then the descriptor's own
    if (!d) { note(notes, "Some layer effects could not be read."); return out; }
    const Json& j = d.value();
    out.on = j.at("masterFXSwitch").asBool(true);
    // "Scl" is what the last resize multiplied them by; the values have it in them.
    const auto one = [&](Type t, const Json& e) {
        if (!e.isObject() || out.list.size() >= 64) return;
        if (e.contains("present") && !e.at("present").asBool()) return;
        Effect k = effectIn(t, e, lightAngle, lightAltitude, notes, corner, page);
        out.list.push_back(std::move(k));
    };
    for (const Names& n : kEffects) {
        if (*n.many && j.at(n.many).isArray()) { for (const Json& e : j.at(n.many).asArray()) one(n.type, e); }
        else if (j.contains(n.key)) one(n.type, j.at(n.key));
    }
    return out;
}

std::vector<uint8_t> effectsToPsd(const Effects& fx, std::string& key) {
    std::map<Type, std::vector<const Effect*>> by;
    bool many = false;
    for (const Effect& e : fx.list) { by[e.type].push_back(&e); many = many || by[e.type].size() > 1; }
    key = many ? "lmfx" : "lfx2";
    uint32_t items = 2;
    for (const Names& n : kEffects) items += by.contains(n.type);
    Out o;
    o.u32(0);
    o.u32(16);
    o.open("null", items);
    o.unit("Scl", "#Prc", 100);
    o.flag("masterFXSwitch", fx.on);
    for (const Names& n : kEffects) {
        const auto it = by.find(n.type);
        if (it == by.end()) continue;
        if (many && *n.many) {
            o.list(n.many, static_cast<uint32_t>(it->second.size()));
            for (const Effect* e : it->second) effectOut(o, *e, n.cls, nullptr);
        } else {
            effectOut(o, *it->second.front(), n.cls, n.key);
        }
    }
    return std::move(o.b);
}

} // namespace qd::photo
