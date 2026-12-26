#include "qd/photo/Commands.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace qd::photo {
namespace {

Colour colourOf(const Json& j, Colour otherwise) {
    const std::string& s = j.asString();
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return otherwise;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    Colour out{0, 0, 0, 255};
    for (size_t i = 1; i + 1 < s.size(); i += 2) {
        const int a = digit(s[i]), b = digit(s[i + 1]);
        if (a < 0 || b < 0) return otherwise;
        out[(i - 1) / 2] = static_cast<uint8_t>(a * 16 + b);
    }
    return out;
}
std::string hex(const Colour& c) {
    char b[10];
    if (c[3] == 255) std::snprintf(b, sizeof b, "#%02X%02X%02X", c[0], c[1], c[2]);
    else std::snprintf(b, sizeof b, "#%02X%02X%02X%02X", c[0], c[1], c[2], c[3]);
    return b;
}

constexpr std::array<const char*, 3> kChannels{"red", "green", "blue"};

struct Args {
    const Json& j;
    bool has(const char* k) const { return j.isObject() && j.contains(k); }
    double num(const char* k, double d = 0) const {
        const double v = has(k) ? j.at(k).asNumber(d) : d;
        return std::isfinite(v) ? v : d;
    }
    float f(const char* k, double d = 0) const { return static_cast<float>(std::clamp(num(k, d), -1e6, 1e6)); }
    int i(const char* k, int d = 0) const { return static_cast<int>(std::lround(std::clamp(num(k, d), -1e6, 1e6))); }
    bool flag(const char* k, bool d = false) const { return has(k) ? j.at(k).asBool(d) : d; }
    std::string text(const char* k) const { return has(k) ? j.at(k).asString() : std::string(); }
    Colour colour(const char* k, Colour d = {0, 0, 0, 255}) const { return has(k) ? colourOf(j.at(k), d) : d; }
    Point point(const char* x = "x", const char* y = "y") const { return {f(x), f(y)}; }
    Combine combine() const {
        const std::string m = text("mode");
        return m == "add" ? Combine::Add : m == "subtract" ? Combine::Subtract : m == "intersect" ? Combine::Intersect : Combine::New;
    }
};

Filter filterFrom(const Args& a) {
    Filter f;
    f.type = a.text("type");
    if (const FilterType* t = filterType(f.type))
        for (const FilterValue& v : t->values) {
            const std::string name(v.name);
            if (!a.has(name.c_str())) continue;
            if (!v.choices.empty()) f.words[name] = a.text(name.c_str());
            else if (v.unit == "colour" && a.j.at(name).isString()) { const Colour c = a.colour(name.c_str()); f.numbers[name] = c[0] * 65536.0 + c[1] * 256.0 + c[2]; }
            else f.numbers[name] = a.j.at(name).isBool() ? a.flag(name.c_str()) : a.num(name.c_str());
        }
    f.front = a.colour("front", f.front);
    f.back = a.colour("back", f.back);
    f.seed = static_cast<uint32_t>(std::clamp(a.num("seed", 1), 0.0, 4294967295.0));
    return f;
}
LayerId idOf(const Document& d, const Args& a) {
    if (a.has("id")) return static_cast<LayerId>(std::clamp(a.num("id"), 0.0, 4294967295.0));
    const Layer* l = d.active();
    return l ? l->id : 0;
}

// "blending": {"self": [[4 levels] of the grey, red, green and blue], "under": the same, "channels": [red, green, blue]}
Json blendingJson(const Blending& b) {
    Json j = Json::object();
    const auto list = [](const std::array<Blending::Range, 4>& from) {
        Json all = Json::array();
        for (const auto& r : from) { Json one = Json::array(); for (const uint8_t v : r) one.push(Json(static_cast<int>(v))); all.push(std::move(one)); }
        return all;
    };
    j["self"] = list(b.self);
    j["under"] = list(b.under);
    Json c = Json::array();
    for (const bool on : b.channels) c.push(Json(on));
    j["channels"] = std::move(c);
    return j;
}
std::shared_ptr<const Blending> blendingFrom(const Json& j, Blending b) {
    const auto list = [&](const char* key, std::array<Blending::Range, 4>& to) {
        if (!j.at(key).isArray()) return;
        for (size_t k = 0; k < 4 && k < j.at(key).asArray().size(); ++k) {
            const Json& r = j.at(key).asArray()[k];
            if (!r.isArray() || r.asArray().size() != 4) continue;
            double last = 0;  // in order, whatever was sent
            for (size_t i = 0; i < 4; ++i) { last = std::clamp(r.asArray()[i].asNumber(), last, 255.0); to[k][i] = static_cast<uint8_t>(last); }
        }
    };
    list("self", b.self);
    list("under", b.under);
    if (j.at("channels").isArray()) for (size_t i = 0; i < 3 && i < j.at("channels").asArray().size(); ++i) b.channels[i] = j.at("channels").asArray()[i].asBool(true);
    return b.plain() ? nullptr : std::make_shared<const Blending>(b);
}

Result<void> setLayer(Document& d, const Args& a) {
    // One value on every selected layer, unless a layer is named.
    std::vector<LayerId> ids = d.state().selected;
    if (a.has("id")) ids = {idOf(d, a)};
    if (ids.empty()) return makeError("no layer is selected");
    Blend mode = Blend::Normal;
    if (a.has("blend")) {
        const std::string key = a.text("blend");
        mode = blendFromPsdKey(key);
        if (blendPsdKey(mode) != key) return makeError("unknown blend mode");
    }
    for (const LayerId id : ids) {
        const Layer* now = d.find(id);
        if (!now) return makeError("no such layer");
        const bool look = a.has("opacity") || a.has("fill") || a.has("blend");
        if (look && now->locked) return makeError("\"" + now->name + "\" is locked");
        const auto r = d.change(id, [&](Layer& l) {
            if (a.has("name") && !a.text("name").empty()) l.name = a.text("name");
            if (a.has("visible")) l.visible = a.flag("visible");
            if (a.has("locked")) l.locked = a.flag("locked");
            if (a.has("lockAlpha")) l.lockAlpha = a.flag("lockAlpha");
            if (a.has("clipped")) l.clipped = a.flag("clipped");
            if (a.has("open")) l.open = a.flag("open");
            if (a.has("opacity")) l.opacity = std::clamp(a.f("opacity"), 0.0f, 1.0f);
            if (a.has("fill")) l.fill = std::clamp(a.f("fill"), 0.0f, 1.0f);
            if (a.has("knockout")) l.knockout = a.text("knockout") == "deep" ? Node::Knockout::Deep : a.text("knockout") == "shallow" ? Node::Knockout::Shallow : Node::Knockout::None;
            if (a.has("clipsTogether")) l.clipsTogether = a.flag("clipsTogether");
            if (a.has("shapes")) l.shapes = a.flag("shapes");
            if (a.has("blending") && a.j.at("blending").isObject()) l.blending = blendingFrom(a.j.at("blending"), l.blending ? *l.blending : Blending{});
            if (a.has("blend") && (mode != Blend::PassThrough || l.kind == Kind::Group)) l.blend = mode;
            if (l.mask) {
                if (a.has("maskEnabled")) l.mask->enabled = a.flag("maskEnabled");
                if (a.has("maskLinked")) l.mask->linked = a.flag("maskLinked");
                if (a.has("maskDensity")) l.mask->density = std::clamp(a.f("maskDensity"), 0.0f, 1.0f);
                if (a.has("maskFeather")) l.mask->feather = std::clamp(a.f("maskFeather"), 0.0f, 1000.0f);
            }
        });
        if (!r) return r;
    }
    return {};
}

Adjustment adjustmentFrom(const Args& a, Adjustment out) {
    if (a.has("type")) out.type = a.text("type");
    if (const AdjustType* t = adjustmentType(out.type))
        for (const AdjustValue& v : t->values) {
            const std::string name(v.name);
            if (a.has(name.c_str())) out.set(v.name, a.j.at(name).isBool() ? a.flag(name.c_str()) : a.num(name.c_str()));
        }
    const auto points = [&](const char* key, Adjustment::Points& into) {
        if (!a.has(key) || !a.j.at(key).isArray()) return;
        const Json& list = a.j.at(key);
        into.clear();
        for (const Json& p : list.asArray()) {
            if (!p.isArray() || p.asArray().size() != 2 || into.size() >= 64) continue;
            into.emplace_back(static_cast<float>(std::clamp(p.asArray()[0].asNumber(), 0.0, 255.0)), static_cast<float>(std::clamp(p.asArray()[1].asNumber(), 0.0, 255.0)));
        }
        std::ranges::sort(into);
    };
    points("points", out.points);
    for (size_t c = 0; c < 3; ++c) points(kChannels[c], out.single[c]);
    const auto three = [](Colour c) { return std::array<uint8_t, 3>{c[0], c[1], c[2]}; };
    if (a.has("dark")) out.dark = three(a.colour("dark"));
    if (a.has("light")) out.light = three(a.colour("light"));
    if (!out.ramp.empty() && (a.has("dark") || a.has("light"))) { out.ramp.front().second = out.dark; out.ramp.back().second = out.light; }  // its ends are those two
    if (a.has("ramp") && a.j.at("ramp").isArray()) {
        out.ramp.clear();
        for (const Json& s : a.j.at("ramp").asArray())
            if (s.isArray() && s.asArray().size() == 2 && out.ramp.size() < 100) out.ramp.emplace_back(static_cast<float>(std::clamp(s.asArray()[0].asNumber(), 0.0, 1.0)), three(colourOf(s.asArray()[1], {0, 0, 0, 255})));
        std::ranges::stable_sort(out.ramp, {}, [](const auto& s) { return s.first; });
        if (out.ramp.size() < 2) out.ramp.clear();
        else { out.dark = out.ramp.front().second; out.light = out.ramp.back().second; }
    }
    if (a.has("table"))
        if (auto c = cubeFromText(a.text("table"))) {
            if (c->name.empty()) c->name = a.text("tableName");
            out.cube = std::make_shared<const Cube>(std::move(*c));
        }
    return out;
}

ShapeSpec shapeFrom(const Args& a, ShapeSpec s) {
    using Type = ShapeSpec::Type;
    if (a.has("shape")) s.type = a.text("shape") == "ellipse" ? Type::Ellipse : a.text("shape") == "line" ? Type::Line : a.text("shape") == "path" ? Type::Path : Type::Rectangle;
    if (a.has("side")) s.side = a.text("side") == "inside" ? ShapeSpec::Side::Inside : a.text("side") == "outside" ? ShapeSpec::Side::Outside : ShapeSpec::Side::Center;
    if (a.has("evenOdd")) s.evenOdd = a.flag("evenOdd");
    if (a.has("path") && a.j.at("path").isArray()) {  // each outline as x, y, x, y ...
        s.path.clear();
        const Json& outlines = a.j.at("path");
        for (const Json& one : outlines.asArray()) {
            Contour c;
            if (one.isArray())
                for (size_t i = 0; i + 1 < one.asArray().size(); i += 2) c.push_back({static_cast<float>(std::clamp(one.asArray()[i].asNumber(), -1e6, 1e6)), static_cast<float>(std::clamp(one.asArray()[i + 1].asNumber(), -1e6, 1e6))});
            if (c.size() > 2) s.path.push_back(std::move(c));
        }
    }
    if (a.has("w")) s.w = a.f("w");
    if (a.has("h")) s.h = a.f("h");
    if (a.has("radius")) s.radius = std::max(0.0f, a.f("radius"));
    if (a.has("filled")) s.filled = a.flag("filled");
    if (a.has("fillColour")) s.fill = a.colour("fillColour");
    if (a.has("stroke")) s.stroke = a.colour("stroke");
    if (a.has("strokeWidth")) s.strokeWidth = std::clamp(a.f("strokeWidth"), 0.0f, 5000.0f);
    return s;
}
const char* shapeName(ShapeSpec::Type t) { return t == ShapeSpec::Type::Ellipse ? "ellipse" : t == ShapeSpec::Type::Line ? "line" : t == ShapeSpec::Type::Path ? "path" : "rectangle"; }

template <typename E, size_t N>
void chosen(const Args& a, const char* k, E& v, const std::array<std::string_view, N>& names) {
    if (const auto it = std::ranges::find(names, std::string_view(a.has(k) ? a.j.at(k).asString() : std::string())); it != names.end()) v = static_cast<E>(it - names.begin());
}
constexpr std::array<std::string_view, 3> kKerning{"metrics", "optical", "none"}, kCaps{"asis", "small", "all"}, kScript{"normal", "super", "sub"}, kWay{"auto", "ltr", "rtl"};
constexpr std::array<std::string_view, 4> kDigits{"asis", "western", "arabic", "persian"};
constexpr std::array<std::string_view, 5> kFill{"no", "start", "center", "end", "all"};

void lookFrom(const Args& a, TextLook& t) {
    const auto num = [&](const char* k, float& v, float lo, float hi) { if (a.has(k)) v = std::clamp(a.f(k, v), lo, hi); };
    const auto yes = [&](const char* k, bool& v) { v = a.flag(k, v); };
    if (a.has("family") && !a.text("family").empty()) t.family = a.text("family");
    if (a.has("weight")) t.weight = std::clamp(a.i("weight"), 1, 1000);
    if (a.has("colour")) t.colour = a.colour("colour");
    num("size", t.size, 1, 5000); num("leading", t.leading, 0.1f, 10); num("pitch", t.pitch, 0, 5000); num("tracking", t.tracking, -1000, 10000); num("kern", t.kern, -1000, 10000);
    num("wide", t.wide, 0.01f, 10); num("high", t.high, 0.01f, 10); num("raise", t.raise, -5000, 5000);
    yes("italic", t.italic); yes("bolder", t.bolder); yes("slanted", t.slanted); yes("underline", t.underline); yes("struck", t.struck);
    chosen(a, "kerning", t.kerning, kKerning); chosen(a, "caps", t.caps, kCaps); chosen(a, "script", t.script, kScript); chosen(a, "digits", t.digits, kDigits);
    if (a.has("features")) t.features = a.text("features").substr(0, 400);
    if (a.has("glyph")) t.glyph = static_cast<unsigned>(std::clamp(a.i("glyph"), 0, 65535));
    if (a.has("language")) t.language = a.text("language").substr(0, 20);
    if (a.has("feature")) {  // one of them, put on, off, or left to the font: "+dlig", "-liga", "dlig"
        std::string f = a.text("feature"), rest;
        const char how = f.empty() ? ' ' : f[0];
        const std::string tag = how == '+' || how == '-' ? f.substr(1) : f;
        for (size_t i = 0; i < t.features.size();) {
            const size_t e = std::min(t.features.find(' ', i), t.features.size());
            const std::string one = t.features.substr(i, e - i), bare = one.substr(one.starts_with('-') ? 1 : 0, 4);
            if (!one.empty() && bare != tag) rest += (rest.empty() ? "" : " ") + one;
            i = e + 1;
        }
        if (how == '+' || how == '-') rest += (rest.empty() ? "" : " ") + std::string(how == '-' ? "-" : "") + tag;
        t.features = rest;
    }
}
void paraFrom(const Args& a, TextPara& p) {
    const auto num = [&](const char* k, float& v) { if (a.has(k)) v = std::clamp(a.f(k, v), -5000.0f, 5000.0f); };
    if (a.has("align")) { const std::string w = a.text("align"); p.align = w == "center" || w == "end" || w == "left" || w == "right" ? w : "start"; p.fill = TextPara::Fill::No; }
    chosen(a, "fill", p.fill, kFill); chosen(a, "way", p.way, kWay);
    num("left", p.left); num("right", p.right); num("first", p.first); num("before", p.before); num("after", p.after);
    if (a.has("kashida")) p.kashida = std::clamp(a.f("kashida"), 0.0f, 1.0f);
    p.hyphens = a.flag("hyphens", p.hyphens);
}
Json lookJson(const TextLook& t) {
    Json j = Json::object();
    j["family"] = Json(t.family); j["weight"] = Json(t.weight); j["italic"] = Json(t.italic); j["size"] = Json(t.size); j["leading"] = Json(t.leading); j["pitch"] = Json(t.pitch); j["tracking"] = Json(t.tracking); j["kern"] = Json(t.kern);
    j["kerning"] = Json(std::string(kKerning[static_cast<size_t>(t.kerning)])); j["wide"] = Json(t.wide); j["high"] = Json(t.high); j["raise"] = Json(t.raise); j["colour"] = Json(hex(t.colour));
    j["bolder"] = Json(t.bolder); j["slanted"] = Json(t.slanted); j["underline"] = Json(t.underline); j["struck"] = Json(t.struck);
    j["caps"] = Json(std::string(kCaps[static_cast<size_t>(t.caps)])); j["script"] = Json(std::string(kScript[static_cast<size_t>(t.script)])); j["digits"] = Json(std::string(kDigits[static_cast<size_t>(t.digits)]));
    j["features"] = Json(t.features); j["language"] = Json(t.language);
    if (t.glyph) j["glyph"] = Json(static_cast<double>(t.glyph));
    return j;
}
Json paraJson(const TextPara& p) {
    Json j = Json::object();
    j["align"] = Json(p.align); j["fill"] = Json(std::string(kFill[static_cast<size_t>(p.fill)])); j["way"] = Json(std::string(kWay[static_cast<size_t>(p.way)]));
    j["left"] = Json(p.left); j["right"] = Json(p.right); j["first"] = Json(p.first); j["before"] = Json(p.before); j["after"] = Json(p.after); j["kashida"] = Json(p.kashida); j["hyphens"] = Json(p.hyphens);
    return j;
}

// With "from" and "to" the letters between them are dressed, and the paragraphs they are in set; without, all of it.
TextSpec textFrom(const Args& a, TextSpec t) {
    if (a.has("text")) {  // what stays at both ends keeps its look
        const std::string next = a.text("text");
        size_t head = 0, tail = 0;
        while (head < next.size() && head < t.text.size() && next[head] == t.text[head]) ++head;
        while (head > 0 && head < next.size() && (static_cast<unsigned char>(next[head]) & 0xC0) == 0x80) --head;
        while (head > 0 && head < t.text.size() && (static_cast<unsigned char>(t.text[head]) & 0xC0) == 0x80) --head;
        while (tail < next.size() - head && tail < t.text.size() - head && next[next.size() - 1 - tail] == t.text[t.text.size() - 1 - tail]) ++tail;
        while (tail > 0 && (static_cast<unsigned char>(next[next.size() - tail]) & 0xC0) == 0x80) --tail;
        const size_t from = lettersOf(std::string_view(t.text).substr(0, head)), to = lettersOf(std::string_view(t.text).substr(0, t.text.size() - tail));
        typeOver(t, from, to, std::string_view(next).substr(head, next.size() - tail - head));
    }
    const size_t all = lettersOf(t.text);
    const size_t from = a.has("from") ? static_cast<size_t>(std::max(0, a.i("from"))) : 0, to = a.has("to") ? static_cast<size_t>(std::max(0, a.i("to"))) : all;
    if (from < to || !a.has("from")) dress(t, from, to, [&](TextLook& l) { lookFrom(a, l); });
    const bool sets = std::ranges::any_of(std::array{"align", "fill", "way", "left", "right", "first", "before", "after", "kashida", "hyphens"}, [&](const char* k) { return a.has(k); });
    if (sets) {
        if (t.para.align == "start") t.para.align = t.align;
        if (!a.has("from")) { paraFrom(a, t.para); for (TextPara& p : t.paras) paraFrom(a, p); }
        else {
            size_t first = 0, last = 0, letter = 0, breaks = 0;
            for (const char c : t.text) { if ((static_cast<unsigned char>(c) & 0xC0) == 0x80) continue; if (c == '\n') { if (letter < from) ++first; if (letter < std::max(to, from + 1) - 1 || letter < from) ++last; ++breaks; } ++letter; }
            if (t.paras.empty()) t.paras.assign(breaks + 1, t.para); else t.paras.resize(breaks + 1, t.paras.back());
            for (size_t i = first; i <= std::min(last, breaks); ++i) paraFrom(a, t.paras[i]);
        }
        t.align = t.para.align;
    }
    if (a.has("paras") && a.j.at("paras").isArray()) { t.paras.clear(); for (const Json& j : a.j.at("paras").asArray()) { TextPara p; paraFrom(Args{j}, p); t.paras.push_back(p); } }
    if (a.has("spans") && a.j.at("spans").isArray()) {
        t.spans.clear();
        for (const Json& j : a.j.at("spans").asArray()) {
            TextSpan p{static_cast<size_t>(std::max(0, Args{j}.i("from"))), static_cast<size_t>(std::max(0, Args{j}.i("to"))), t};
            if (j.contains("look")) lookFrom(Args{j.at("look")}, p.look);
            p.end = std::min(p.end, all);
            if (p.begin < p.end && (t.spans.empty() || p.begin >= t.spans.back().end)) t.spans.push_back(std::move(p));
        }
    }
    if (a.has("boxWidth")) t.boxWidth = std::max(0.0f, a.f("boxWidth"));
    if (a.has("boxHeight")) t.boxHeight = std::max(0.0f, a.f("boxHeight"));
    if (a.has("warp")) {
        const Args w{a.j.at("warp")};
        if (w.has("style")) { const std::string n = w.text("style"); t.warp.style = std::ranges::find(kWarps, std::string_view(n)) != kWarps.end() ? n : "none"; }
        t.warp.bend = std::clamp(w.f("bend", t.warp.bend), -1.0f, 1.0f);
        t.warp.across = std::clamp(w.f("across", t.warp.across), -1.0f, 1.0f);
        t.warp.down = std::clamp(w.f("down", t.warp.down), -1.0f, 1.0f);
        t.warp.upright = w.flag("upright", t.warp.upright);
    }
    t.vertical = a.flag("vertical", t.vertical);
    t.sharp = a.flag("sharp", t.sharp);
    return t;
}

Result<void> selectShape(Document& d, std::vector<Contour> contours, const Args& a) {
    d.setSelection(cover(contours, d.area(), Rule::NonZero, a.flag("antialias", true)), a.combine(), std::clamp(a.f("feather"), 0.0f, 1000.0f));
    return {};
}

Result<void> done(const Result<LayerId>& r) { return r ? Result<void>{} : Result<void>(r.error()); }

struct Command {
    CommandInfo info;
    Result<void> (*go)(Document&, const Args&);
    bool step = true;  // adds to the history
};

Result<void> bendLayers(Document& d, const Args& a) {
    if (auto r = d.transformBegin(a.text("what") == "selection" ? Document::Moves::Selection : a.flag("copy") ? Document::Moves::Copy : Document::Moves::Picture); !r) return r;
    const auto r = d.transformBend(bendFromJson(a.j));
    d.transformEnd(static_cast<bool>(r));
    return r;
}
Result<void> turnLayer(Document& d, const Args& a) {
    if (!d.active()) return makeError("no layer is selected");
    if (auto r = d.transformBegin(a.text("what") == "selection" ? Document::Moves::Selection : a.flag("copy") ? Document::Moves::Copy : Document::Moves::Picture); !r) return r;
    const Rect b = d.transformBox();
    const double cx = b.x + b.w / 2.0, cy = b.y + b.h / 2.0, t = a.num("degrees") * 3.14159265358979323846 / 180;
    double c = std::cos(t), s = std::sin(t);
    // Quarter turns land on whole pixels.
    if (std::fabs(c) < 1e-12) c = 0;
    if (std::fabs(s) < 1e-12) s = 0;
    const Affine m = Affine::move(cx + a.num("dx"), cy + a.num("dy")) * Affine{c, s, -s, c, 0, 0} * Affine::scale(a.num("scaleX", 1), a.num("scaleY", 1)) * Affine::move(-cx, -cy);
    const auto r = d.transformTo(m);
    d.transformEnd(static_cast<bool>(r));
    return r;
}

Raster inverted(const Raster& grey) {
    Raster out(1, static_cast<uint8_t>(255 - grey.outside()));
    std::vector<uint8_t> px;
    grey.eachTile([&](int tx, int ty, std::span<const uint8_t> from) {
        px.assign(from.begin(), from.end());
        for (uint8_t& v : px) v = static_cast<uint8_t>(255 - v);
        out.setTile(tx, ty, px);
    });
    return out;
}

const std::vector<Command>& table() {
    using D = Document&;
    using A = const Args&;
    static const std::vector<Command> all{
        {{"layer.new", "New Layer"}, [](D d, A a) -> Result<void> { d.addPixels(a.text("name"), {}, nullptr); return {}; }},
        {{"layer.newGroup", "New Group"}, [](D d, A) { return done(d.addGroup()); }},
        {{"layer.group", "Group Layers"}, [](D d, A) { return d.group(); }},
        {{"layer.ungroup", "Ungroup Layers"}, [](D d, A) { return d.ungroup(); }},
        {{"layer.duplicate", "Duplicate Layer"}, [](D d, A) { return d.duplicate(); }},
        {{"layer.delete", "Delete Layer"}, [](D d, A) { return d.remove(); }},
        {{"layer.set", "Layer Settings"}, setLayer},
        {{"layer.select", "Select Layer"}, [](D d, A a) -> Result<void> {
             std::vector<LayerId> ids;
             if (a.has("ids") && a.j.at("ids").isArray()) {
                 const Json& list = a.j.at("ids");
                 for (const Json& v : list.asArray()) ids.push_back(static_cast<LayerId>(std::clamp(v.asNumber(), 0.0, 4294967295.0)));
             } else {
                 const LayerId id = idOf(d, a);
                 if (a.flag("add")) ids = d.state().selected;
                 const bool had = std::erase(ids, id) > 0;
                 if (!had || ids.empty()) ids.push_back(id);
             }
             return d.select(std::move(ids), a.flag("mask"));
         }, false},
        {{"layer.place", "Move Layer"}, [](D d, A a) { return d.place(idOf(d, a), static_cast<LayerId>(std::max(0, a.i("parent"))), a.i("index")); }},
        {{"layer.forward", "Bring Forward"}, [](D d, A) { return d.shift(1); }},
        {{"layer.backward", "Send Backward"}, [](D d, A) { return d.shift(-1); }},
        {{"layer.front", "Bring to Front"}, [](D d, A) { return d.shift(100000); }},
        {{"layer.back", "Send to Back"}, [](D d, A) { return d.shift(-100000); }},
        {{"layer.mergeDown", "Merge Down"}, [](D d, A) { return d.mergeDown(); }},
        {{"layer.flatten", "Flatten Image"}, [](D d, A) { return d.flattenAll(); }},
        {{"layer.stamp", "Stamp Visible"}, [](D d, A) { return d.stampVisible(); }},
        {{"layer.rasterize", "Rasterize Layer"}, [](D d, A) { return d.rasterize(); }},
        {{"layer.via.copy", "Layer Via Copy"}, [](D d, A) { return d.liftSelection(false); }},
        {{"layer.via.cut", "Layer Via Cut"}, [](D d, A) { return d.liftSelection(true); }},
        {{"layer.nudge", "Move"}, [](D d, A a) { return d.nudge(a.i("dx"), a.i("dy")); }},
        {{"layer.align", "Align Layer"}, [](D d, A a) { return d.alignLayers(a.text("to")); }},
        {{"layer.distribute", "Distribute Layers"}, [](D d, A a) { return d.distributeLayers(a.text("to")); }},
        {{"layer.deleteHidden", "Delete Hidden Layers"}, [](D d, A) { return d.removeHidden(); }},
        {{"layer.matte", "Remove Matte"}, [](D d, A a) { return d.removeMatte(a.text("from") != "white"); }},
        {{"layer.defringe", "Defringe"}, [](D d, A a) { return d.defringe(a.i("width", 1)); }},
        {{"layer.reverse", "Reverse Layer Order"}, [](D d, A) { return d.reverseOrder(); }},
        {{"layer.mergeVisible", "Merge Visible"}, [](D d, A) { return d.mergeVisible(); }},
        {{"layer.all", "Select All Layers"}, [](D d, A) -> Result<void> { d.selectAllLayers(); return {}; }},
        {{"layer.none", "Deselect Layers"}, [](D d, A) -> Result<void> { d.selectNoLayer(); return {}; }},
        {{"layer.turn", "Transform Layer"}, turnLayer},
        {{"layer.bend", "Free Transform"}, bendLayers},
        {{"layer.clip", "Clipping Mask"}, [](D d, A) -> Result<void> {
             const Layer* l = d.active();
             if (!l) return makeError("no layer is selected");
             const bool on = !l->clipped;
             return d.change(l->id, [on](Layer& k) { k.clipped = on; });
         }},
        // One effect of a layer: made as new ones come when it is not there yet, then with the values given. `n` tells two
        // of a kind apart.
        {{"effect.set", "Layer Effect"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l) return makeError("no layer is selected");
             Effect::Type t{};
             if (!effectFromId(a.text("effect"), t)) return makeError("unknown effect \"" + a.text("effect") + "\"");
             Effects fx = l->effects ? *l->effects : Effects{};
             int n = std::max(0, a.i("n"));
             auto at = std::ranges::find_if(fx.list, [&](const Effect& e) { return e.type == t && n-- == 0; });
             if (at == fx.list.end()) {
                 if (fx.list.size() >= 64) return makeError("the layer has too many effects");
                 at = fx.list.insert(std::ranges::find_if(fx.list, [&](const Effect& e) { return e.type > t; }), effectOf(t));
                 fx.on = true;
             }
             *at = effectFrom(a.j, *at);
             return d.setEffects(l->id, std::move(fx));
         }},
        {{"effect.remove", "Delete Layer Effect"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l || !l->effects) return makeError("the layer has no effects");
             Effect::Type t{};
             if (!effectFromId(a.text("effect"), t)) return makeError("unknown effect \"" + a.text("effect") + "\"");
             Effects fx = *l->effects;
             int n = std::max(0, a.i("n"));
             const auto at = std::ranges::find_if(fx.list, [&](const Effect& e) { return e.type == t && n-- == 0; });
             if (at == fx.list.end()) return makeError("the layer does not have this effect");
             fx.list.erase(at);
             return d.setEffects(l->id, std::move(fx));
         }},
        // All of them at once: { on, list }. What Paste Layer Style and a dialog's Cancel send.
        {{"effects.set", "Layer Style"}, [](D d, A a) -> Result<void> {
             std::vector<LayerId> ids = d.state().selected;
             if (a.has("id")) ids = {idOf(d, a)};
             if (ids.empty()) return makeError("no layer is selected");
             for (const LayerId id : ids) if (auto r = d.setEffects(id, effectsFrom(a.j)); !r) return r;
             return {};
         }},
        {{"effects.show", "Layer Effects Visibility"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l || !l->effects) return makeError("the layer has no effects");
             Effects fx = *l->effects;
             fx.on = a.flag("on", !fx.on);
             return d.setEffects(l->id, std::move(fx));
         }},
        {{"effects.clear", "Clear Layer Style"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l || !l->effects) return makeError("the layer has no effects");
             return d.setEffects(l->id, {});
         }},
        {{"effects.bake", "Rasterize Layer Style"}, [](D d, A) { return d.bakeEffects(); }},
        {{"mask.add", "Add Layer Mask"}, [](D d, A a) { return d.addMask(a.text("from") == "hide" ? MaskFrom::Black : a.text("from") == "reveal" ? MaskFrom::White : a.text("from") == "notSelection" ? MaskFrom::NotSelection : a.text("from") == "transparency" ? MaskFrom::Transparency : MaskFrom::Selection); }},
        {{"mask.delete", "Delete Layer Mask"}, [](D d, A) { return d.removeMask(false); }},
        {{"mask.apply", "Apply Layer Mask"}, [](D d, A) { return d.removeMask(true); }},
        {{"adjust.new", "New Adjustment Layer"}, [](D d, A a) -> Result<void> {
             const LayerId id = d.addAdjustment(a.text("type"));
             if (!id) return makeError("unknown adjustment \"" + a.text("type") + "\"");
             return d.setAdjustment(id, adjustmentFrom(a, d.find(id)->adjust));
         }},
        {{"adjust.set", "Modify Adjustment"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l || l->kind != Kind::Adjustment) return makeError("the layer is not an adjustment");
             return d.setAdjustment(l->id, adjustmentFrom(a, l->adjust));
         }},
        {{"image.adjust", "Adjustment"}, [](D d, A a) -> Result<void> {
             if (!adjustmentType(a.text("type"))) return makeError("unknown adjustment \"" + a.text("type") + "\"");
             return d.applyAdjustment(adjustmentFrom(a, {}));
         }},
        {{"image.auto", "Auto Tone"}, [](D d, A a) { return d.autoTone(a.text("how") == "contrast" ? AutoTone::Contrast : a.text("how") == "colour" ? AutoTone::Colour : AutoTone::Tone); }},
        {{"image.desaturate", "Desaturate"}, [](D d, A) {
             Adjustment grey;
             grey.type = "hue";
             grey.set("saturation", -100);
             return d.applyAdjustment(grey);
         }},
        {{"image.equalize", "Equalize"}, [](D d, A) { return d.equalize(); }},
        {{"text.new", "New Text"}, [](D d, A a) { return done(d.addText(textFrom(a, {}), a.point(), a.flag("baseline"))); }},
        {{"text.type", "Edit Text"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l || l->kind != Kind::Text) return makeError("the layer is not text");
             TextSpec t = l->text;
             const auto from = static_cast<size_t>(std::max(0, a.i("from")));
             const std::string in = a.text("insert");
             typeOver(t, from, static_cast<size_t>(std::max(0, a.i("to"))), in);
             if (!in.empty()) dress(t, from, from + lettersOf(in), [&](TextLook& l) { lookFrom(a, l); });  // what was chosen for it before it was typed
             return d.setText(l->id, t);
         }},
        {{"text.shape", "Convert to Shape"}, [](D d, A) { return d.textToShape(); }},
        {{"text.set", "Edit Text"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l || l->kind != Kind::Text) return makeError("the layer is not text");
             return d.setText(l->id, textFrom(a, l->text));
         }},
        {{"shape.new", "New Shape"}, [](D d, A a) -> Result<void> {
             const ShapeSpec s = shapeFrom(a, {});
             if (s.w == 0 && s.h == 0) return makeError("the shape has no size");
             return done(d.addShape(s, a.point()));
         }},
        {{"shape.set", "Edit Shape"}, [](D d, A a) -> Result<void> {
             const Layer* l = d.find(idOf(d, a));
             if (!l || l->kind != Kind::Shape) return makeError("the layer is not a shape");
             return d.setShape(l->id, shapeFrom(a, l->shape));
         }},
        {{"select.all", "Select All"}, [](D d, A) -> Result<void> { d.setSelection(cover(std::vector<Contour>{rectangle(0, 0, float(d.width()), float(d.height()))}, d.area())); return {}; }},
        {{"select.none", "Deselect"}, [](D d, A) -> Result<void> { d.setSelection(std::nullopt); return {}; }},
        {{"select.again", "Reselect"}, [](D d, A) { return d.reselect(); }},
        {{"select.inverse", "Select Inverse"}, [](D d, A) -> Result<void> { d.invertSelection(); return {}; }},
        {{"select.rectangle", "Rectangular Marquee"}, [](D d, A a) { return selectShape(d, {rectangle(a.f("x"), a.f("y"), a.f("w"), a.f("h"))}, a); }},
        {{"select.ellipse", "Elliptical Marquee"}, [](D d, A a) { return selectShape(d, {ellipse(a.f("x"), a.f("y"), a.f("w"), a.f("h"))}, a); }},
        {{"select.path", "Lasso"}, [](D d, A a) -> Result<void> {
             Contour c;
             if (a.has("points") && a.j.at("points").isArray()) {
                 const Json& list = a.j.at("points");
                 for (const Json& p : list.asArray())
                     if (p.isArray() && p.asArray().size() == 2) c.push_back({static_cast<float>(p.asArray()[0].asNumber()), static_cast<float>(p.asArray()[1].asNumber())});
             }
             if (c.size() < 3) return makeError("a selection needs at least three points");
             return selectShape(d, {std::move(c)}, a);
         }},
        {{"select.similar", "Magic Wand"}, [](D d, A a) { return d.selectSimilar(a.point(), std::clamp(a.i("tolerance", 32), 0, 255), a.flag("contiguous", true), a.flag("allLayers"), a.combine()); }},
        {{"select.modify", "Modify Selection"}, [](D d, A a) { return d.modifySelection(a.text("how"), a.f("amount", 5)); }},
        {{"select.layer", "Load Selection"}, [](D d, A a) { return d.selectFromLayer(idOf(d, a)); }},
        {{"select.grow", "Grow"}, [](D d, A a) { return d.growSelection(std::clamp(a.i("tolerance", 32), 0, 255), false, a.flag("allLayers")); }},
        {{"select.alike", "Similar"}, [](D d, A a) { return d.growSelection(std::clamp(a.i("tolerance", 32), 0, 255), true, a.flag("allLayers")); }},
        {{"edit.fill", "Fill"}, [](D d, A a) {
             if (a.text("colour") == "like") return d.fillLike();
             Colour c = a.colour("colour");
             if (a.has("opacity")) c[3] = static_cast<uint8_t>(std::lround(c[3] * std::clamp(a.f("opacity"), 0.0f, 1.0f)));
             return d.fillWith(c, a.flag("keepClear"));
         }},
        {{"edit.stroke", "Stroke"}, [](D d, A a) {
             Colour c = a.colour("colour");
             if (a.has("opacity")) c[3] = static_cast<uint8_t>(std::lround(c[3] * std::clamp(a.f("opacity"), 0.0f, 1.0f)));
             const std::string side = a.text("side");
             return d.strokeSelection(a.f("width", 1), c, side == "inside" ? ShapeSpec::Side::Inside : side == "outside" ? ShapeSpec::Side::Outside : ShapeSpec::Side::Center);
         }},
        {{"edit.clear", "Clear"}, [](D d, A) { return d.clearPixels(); }},
        {{"edit.bucket", "Paint Bucket"}, [](D d, A a) { return d.bucket(a.point(), std::clamp(a.i("tolerance", 32), 0, 255), a.flag("contiguous", true), a.colour("colour")); }},
        {{"edit.eraseLike", "Magic Eraser"}, [](D d, A a) { return d.eraseLike(a.point(), std::clamp(a.i("tolerance", 32), 0, 255), a.flag("contiguous", true), a.flag("allLayers"), a.num("opacity", 1)); }},
        {{"edit.patch", "Patch"}, [](D d, A a) { return d.patch(a.i("dx"), a.i("dy"), a.flag("there")); }},
        {{"edit.fillLike", "Content-Aware Fill"}, [](D d, A) { return d.fillLike(); }},
        {{"edit.redEye", "Red Eye"}, [](D d, A a) { return d.mendEyes(a.point(), a.num("pupil", 0.5f), a.num("darken", 0.5f)); }},
        {{"history.source", "History Source"}, [](D d, A a) { return d.historySource(a.i("snapshot", -1), a.i("step", -1)); }, false},
        {{"edit.gradient", "Gradient"}, [](D d, A a) { return d.drawGradient(a.text("kind") == "radial" ? GradientKind::Radial : GradientKind::Linear, a.point("x0", "y0"), a.point("x1", "y1"), a.colour("from"), a.colour("to", {255, 255, 255, 255})); }},
        {{"filter.blur", "Gaussian Blur"}, [](D d, A a) {
             Filter f;
             f.type = "gaussian";
             f.numbers["radius"] = a.num("radius", 5);
             return d.applyFilter(f);
         }},
        {{"filter.run", "Filter"}, [](D d, A a) { return d.applyFilter(filterFrom(a)); }},
        {{"filter.gallery", "Filter Gallery"}, [](D d, A a) { return d.applyFilters(filtersFromJson(a.j)); }},
        {{"filter.raw", "RawDraft"}, [](D d, A a) {
             const Raw raw = rawFromJson(a.has("raw") ? a.j.at("raw") : a.j);
             return raw.plain() ? Result<void>(makeError("nothing was changed")) : d.applyRaw(raw);
         }},
        {{"filter.liquify", "Liquify"}, [](D d, A a) { return d.applyLiquify(liquidFromJson(a.has("strokes") ? a.j.at("strokes") : a.j)); }},
        {{"filter.puppet", "Puppet Warp"}, [](D d, A a) { return d.applyPuppet(puppetFromJson(a.j)); }},
        {{"filter.planes", "Perspective Warp"}, [](D d, A a) { return d.applyPlanes(planesFromJson(a.j)); }},
        {{"smart.convert", "Convert to Smart Object"}, [](D d, A) { return d.toSmart(); }},
        {{"smart.copy", "New Smart Object via Copy"}, [](D d, A) { return d.smartCopy(); }},
        {{"smart.layers", "Convert to Layers"}, [](D d, A) { return d.smartToLayers(); }},
        {{"smart.filters", "Smart Filters"}, [](D d, A a) { return d.changeSmart(idOf(d, a), [&](Smart& s) -> Result<void> {
             if (a.flag("clear")) { s.filters.clear(); s.mask.reset(); s.filtersOn = true; return {}; }
             if (s.filters.empty()) return makeError("the layer has no smart filters");
             s.filtersOn = a.flag("on", !s.filtersOn);
             return {};
         }); }},
        {{"smart.filter", "Smart Filter"}, [](D d, A a) { return d.changeSmart(idOf(d, a), [&](Smart& s) -> Result<void> {
             const int at = a.i("at", -1);
             if (at < 0 || at >= static_cast<int>(s.filters.size())) return makeError("there is no such filter on the layer");
             SmartFilter& f = s.filters[static_cast<size_t>(at)];
             if (a.has("on")) f.on = a.flag("on");
             if (a.has("opacity")) f.opacity = std::clamp(a.f("opacity"), 0.0f, 1.0f);
             if (a.has("blend")) { const Blend b = blendFromPsdKey(a.text("blend")); if (b == Blend::PassThrough || blendPsdKey(b) != a.text("blend")) return makeError("unknown blend mode"); f.blend = b; }
             if (a.flag("delete")) s.filters.erase(s.filters.begin() + at);
             else if (a.has("to")) {
                 const int to = std::clamp(a.i("to"), 0, static_cast<int>(s.filters.size()) - 1);
                 SmartFilter one = std::move(f);
                 s.filters.erase(s.filters.begin() + at);
                 s.filters.insert(s.filters.begin() + to, std::move(one));
             }
             if (s.filters.empty()) s.mask.reset();
             return {};
         }); }},
        {{"smart.mask", "Filter Mask"}, [](D d, A a) { return d.changeSmart(idOf(d, a), [&](Smart& s) -> Result<void> {
             if (s.filters.empty()) return makeError("the layer has no smart filters");
             const std::string from = a.text("from");
             if (from == "delete") { s.mask.reset(); return {}; }
             if (from == "selection") {
                 if (!d.state().selection) return makeError("nothing is selected");
                 s.mask = d.state().selection;
                 s.maskX = s.maskY = 0;
                 return {};
             }
             if (from == "invert") { s.mask = std::make_shared<const Raster>(s.mask ? inverted(*s.mask) : Raster(1, 0)); if (!s.mask) s.maskX = s.maskY = 0; return {}; }
             if (from == "white" || from == "black") { s.mask = std::make_shared<const Raster>(Raster(1, from == "white" ? uint8_t{255} : uint8_t{0})); s.maskX = s.maskY = 0; return {}; }
             return makeError("a mask is made from white, black, invert or selection");
         }); }},
        {{"filter.sharpen", "Unsharp Mask"}, [](D d, A a) { return d.applySharpen(a.f("radius", 1.5), a.f("amount", 1)); }},
        {{"image.crop", "Crop"}, [](D d, A a) { return d.crop({a.i("x"), a.i("y"), a.i("w"), a.i("h")}, a.flag("delete"), a.has("fill") ? std::optional(a.colour("fill")) : std::nullopt); }},
        {{"image.cropToSelection", "Crop"}, [](D d, A) -> Result<void> {
             if (d.selectionBox().empty()) return makeError("nothing is selected");
             return d.crop(d.selectionBox(), false);
         }},
        {{"image.trim", "Trim"}, [](D d, A a) { return d.trim(a.text("by") == "topLeft" ? TrimBy::TopLeft : a.text("by") == "bottomRight" ? TrimBy::BottomRight : TrimBy::Transparent, a.flag("top", true), a.flag("bottom", true), a.flag("left", true), a.flag("right", true)); }},
        {{"image.reveal", "Reveal All"}, [](D d, A) { return d.revealAll(); }},
        {{"image.turn", "Rotate Canvas"}, [](D d, A a) { return d.turnBy(a.num("degrees")); }},
        {{"image.size", "Image Size"}, [](D d, A a) -> Result<void> {
             constexpr std::pair<const char*, Resample> ways[] = {{"nearest", Resample::Nearest}, {"bilinear", Resample::Bilinear}, {"bicubic", Resample::Bicubic}, {"smoother", Resample::Smoother}, {"sharper", Resample::Sharper}};
             Resample how = Resample::Automatic;
             for (const auto& [name, w] : ways) if (a.text("how") == name) how = w;
             const int w = a.i("w", d.width()), h = a.i("h", d.height());
             if (a.has("ppi")) d.setResolution(a.f("ppi", 72));
             return w == d.width() && h == d.height() && a.has("ppi") ? Result<void>{} : d.resizeImage(w, h, how, a.flag("styles", true));
         }},
        {{"image.resolution", "Resolution"}, [](D d, A a) -> Result<void> { d.setResolution(a.f("ppi", 72)); return {}; }},
        {{"image.canvas", "Canvas Size"}, [](D d, A a) { return d.resizeCanvas(a.i("w"), a.i("h"), std::clamp(a.f("anchorX", 0.5), 0.0f, 1.0f), std::clamp(a.f("anchorY", 0.5), 0.0f, 1.0f), a.has("fill") ? std::optional(a.colour("fill")) : std::nullopt); }},
        {{"image.rotate", "Rotate Canvas"}, [](D d, A a) { return d.turn(a.i("quarters", 1)); }},
        {{"image.flip", "Flip Canvas"}, [](D d, A a) { return d.flip(a.text("way") != "vertical"); }},
        {{"guide.add", "New Guide"}, [](D d, A a) { return d.addGuide({a.text("way") != "horizontal", a.f("at")}); }},
        {{"guide.move", "Move Guide"}, [](D d, A a) { return d.moveGuide(static_cast<size_t>(std::max(0, a.i("index"))), a.f("at")); }},
        {{"guide.remove", "Delete Guide"}, [](D d, A a) { return d.removeGuide(static_cast<size_t>(std::max(0, a.i("index")))); }},
        {{"guide.clear", "Clear Guides"}, [](D d, A) -> Result<void> { d.clearGuides(); return {}; }},
        {{"guide.layout", "New Guide Layout"}, [](D d, A a) {
             return d.layOutGuides({a.i("columns"), a.i("rows"), a.f("gutterX"), a.f("gutterY"), a.f("left"), a.f("top"), a.f("right"), a.f("bottom"), a.flag("margins"), a.flag("clear", true)});
         }},
        {{"history.undo", "Undo"}, [](D d, A) -> Result<void> { return d.undo() ? Result<void>{} : makeError("there is nothing to undo"); }, false},
        {{"history.redo", "Redo"}, [](D d, A) -> Result<void> { return d.redo() ? Result<void>{} : makeError("there is nothing to redo"); }, false},
        // Drops what "live" changes did since the last step: a dialog that is cancelled, or about to try other values.
        {{"history.revert", "Revert"}, [](D d, A) -> Result<void> { d.goTo(d.historyIndex()); return {}; }, false},
        {{"history.clear", "Clear History"}, [](D d, A) -> Result<void> { d.clearHistory(); return {}; }, false},
        {{"history.delete", "Delete State"}, [](D d, A) { return d.dropStep(); }, false},
        {{"snapshot.new", "New Snapshot"}, [](D d, A a) { return d.takeSnapshot(a.text("name"), a.text("from") == "merged" ? ShotFrom::Merged : a.text("from") == "layer" ? ShotFrom::Layer : ShotFrom::Document); }, false},
        {{"snapshot.go", "Snapshot"}, [](D d, A a) { return d.toSnapshot(static_cast<size_t>(std::max(0, a.i("index")))); }},
        {{"snapshot.name", "Rename Snapshot"}, [](D d, A a) { return d.nameSnapshot(static_cast<size_t>(std::max(0, a.i("index"))), a.text("name")); }, false},
        {{"snapshot.delete", "Delete Snapshot"}, [](D d, A a) { return d.dropSnapshot(static_cast<size_t>(std::max(0, a.i("index")))); }, false},
        {{"history.go", "History"}, [](D d, A a) -> Result<void> { return d.goTo(static_cast<size_t>(std::max(0, a.i("index")))) ? Result<void>{} : makeError("no such history state"); }, false},
    };
    return all;
}

// What the history calls a step, when the command alone says too little.
std::string labelFor(const Command& c, const Args& a) {
    if (a.has("label") && !a.text("label").empty()) return a.text("label");
    if (c.info.name == "layer.set") {
        constexpr std::pair<const char*, const char*> what[] = {{"opacity", "Opacity Change"}, {"fill", "Fill Opacity Change"}, {"blend", "Blending Change"}, {"visible", "Layer Visibility"}, {"name", "Name Change"}, {"clipped", "Clipping Mask"}, {"locked", "Lock Layer"}, {"lockAlpha", "Lock Transparency"}, {"maskEnabled", "Layer Mask Visibility"}, {"maskDensity", "Mask Density"}, {"maskFeather", "Mask Feather"}, {"knockout", "Blending Options"}, {"clipsTogether", "Blending Options"}, {"shapes", "Blending Options"}, {"blending", "Blending Options"}};
        for (const auto& [key, label] : what)
            if (a.has(key)) return label;
    }
    if (c.info.name == "filter.run") if (const FilterType* t = filterType(a.text("type"))) return std::string(t->label);
    if (c.info.name == "image.auto" && a.text("how") != "tone") return a.text("how") == "contrast" ? "Auto Contrast" : "Auto Color";
    if (c.info.name == "effect.set" || c.info.name == "effect.remove") {
        const Json all = describeEffects();
        for (const Json& e : all.asArray()) if (e.at("id").asString() == a.text("effect")) return e.at("label").asString();
    }
    if (c.info.name == "adjust.new" || c.info.name == "image.adjust")
        if (const AdjustType* t = adjustmentType(a.text("type"))) return std::string(t->label) + (c.info.name == "adjust.new" ? " Layer" : "");
    return std::string(c.info.label);
}

} // namespace

std::vector<CommandInfo> commands() {
    std::vector<CommandInfo> out;
    for (const Command& c : table()) out.push_back(c.info);
    return out;
}

namespace {
// What stays a filter on a smart object instead of changing pixels.
bool staysFilter(std::string_view name) { return name == "filter.run" || name == "filter.blur" || name == "filter.sharpen" || name == "filter.gallery" || name == "filter.raw" || name == "filter.liquify" || name == "filter.puppet" || name == "filter.planes" || name == "image.adjust"; }
}  // namespace
Result<void> run(Document& doc, std::string_view name, const Json& args) {
    const auto it = std::ranges::find(table(), name, [](const Command& c) { return c.info.name; });
    if (it == table().end()) return makeError("unknown command \"" + std::string(name) + "\"");
    if (doc.stroking() || doc.transforming()) return makeError("finish the current stroke or transform first");
    const Args a{args};
    if (it->step) {
        const Document::Checkpoint before = doc.checkpoint();
        const bool stays = staysFilter(name) && doc.onSmart();
        Json kept;
        if (stays) {
            kept = Json::object();
            if (args.isObject()) for (const auto& [k, v] : args.asObject()) if (k != "live" && k != "smartAt") kept[k] = v;
        }
        auto r = stays ? doc.addSmartFilter({std::string(name), labelFor(*it, a), std::move(kept), true, Blend::Normal, 1}, a.has("smartAt") ? a.i("smartAt") : -1) : it->go(doc, a);
        if (!r) { doc.restore(before); return r; }
        // Opening a group in the panel is not an edit.
        if (!a.flag("live") && !(name == "layer.set" && a.has("open") && args.size() <= 2)) doc.commit(labelFor(*it, a));
        return r;
    }
    return it->go(doc, a);
}

// ---------------------------------------------------------------- describing

namespace {
Json boxJson(const Rect& r) { return Json(Json::Array{Json(r.x), Json(r.y), Json(r.w), Json(r.h)}); }

Json adjustJson(const Adjustment& a, bool whole = true) {
    Json j = Json::object();
    j["type"] = Json(a.type);
    if (const AdjustType* t = adjustmentType(a.type)) {
        for (const AdjustValue& v : t->values) j[std::string(v.name)] = Json(a.value(v.name));
        if (t->extra == AdjustType::Extra::Curve) {
            const auto list = [](const Adjustment::Points& from) {
                Json p = Json::array();
                for (const auto& [x, y] : from) p.push(Json(Json::Array{Json(x), Json(y)}));
                return p;
            };
            j["points"] = list(a.points);
            for (size_t c = 0; c < 3; ++c)
                if (!a.single[c].empty()) j[kChannels[c]] = list(a.single[c]);
        }
        if (t->extra != AdjustType::Extra::None && t->extra != AdjustType::Extra::Curve) {
            j["light"] = Json(hex({a.light[0], a.light[1], a.light[2], 255}));
            if (t->extra == AdjustType::Extra::TwoColours) j["dark"] = Json(hex({a.dark[0], a.dark[1], a.dark[2], 255}));
            if (!a.ramp.empty()) {
                Json ramp = Json::array();
                for (const auto& [at, c] : a.ramp) ramp.push(Json(Json::Array{Json(at), Json(hex({c[0], c[1], c[2], 255}))}));
                j["ramp"] = std::move(ramp);
            }
            if (a.cube) { j["tableName"] = Json(a.cube->name); if (whole) j["table"] = Json(cubeToText(*a.cube)); }
        }
    }
    return j;
}
Json textJson(const TextSpec& t) {
    Json j = lookJson(t), para = paraJson(t.para);
    if (t.para.align == "start") para["align"] = Json(t.align);
    for (const auto& [k, v] : para.asObject()) j[k] = v;
    j["text"] = Json(t.text); j["boxWidth"] = Json(t.boxWidth); j["boxHeight"] = Json(t.boxHeight); j["vertical"] = Json(t.vertical); j["sharp"] = Json(t.sharp);
    if (!t.spans.empty()) {
        Json all = Json::array();
        for (const TextSpan& p : t.spans) { Json one = Json::object(); one["from"] = Json(static_cast<double>(p.begin)); one["to"] = Json(static_cast<double>(p.end)); one["look"] = lookJson(p.look); all.push(std::move(one)); }
        j["spans"] = std::move(all);
    }
    if (!t.paras.empty()) { Json all = Json::array(); for (const TextPara& p : t.paras) all.push(paraJson(p)); j["paras"] = std::move(all); }
    if (t.warp.style != "none") { Json w = Json::object(); w["style"] = Json(t.warp.style); w["bend"] = Json(t.warp.bend); w["across"] = Json(t.warp.across); w["down"] = Json(t.warp.down); w["upright"] = Json(t.warp.upright); j["warp"] = std::move(w); }
    return j;
}
Json shapeJson(const ShapeSpec& s, bool withPath) {
    Json j = Json::object();
    j["shape"] = Json(shapeName(s.type)); j["w"] = Json(s.w); j["h"] = Json(s.h); j["radius"] = Json(s.radius);
    j["filled"] = Json(s.filled); j["fillColour"] = Json(hex(s.fill)); j["stroke"] = Json(hex(s.stroke)); j["strokeWidth"] = Json(s.strokeWidth);
    j["side"] = Json(s.side == ShapeSpec::Side::Inside ? "inside" : s.side == ShapeSpec::Side::Outside ? "outside" : "center");
    if (withPath && s.type == ShapeSpec::Type::Path) {
        Json all = Json::array();
        for (const Contour& c : s.path) {
            Json one = Json::array();
            for (const Point& p : c) { one.push(Json(p.x)); one.push(Json(p.y)); }
            all.push(std::move(one));
        }
        j["path"] = std::move(all);
        j["evenOdd"] = Json(s.evenOdd);
    }
    return j;
}
constexpr std::array<const char*, 6> kKinds{"pixel", "group", "adjustment", "text", "shape", "smart"};
Affine affineFrom(const Json& j) {
    const Json::Array v = j.asArray();
    if (v.size() != 6) return {};
    const auto n = [&](size_t i) { const double k = v[i].asNumber(); return std::isfinite(k) ? std::clamp(k, -1e6, 1e6) : 0.0; };
    return {n(0), n(1), n(2), n(3), n(4), n(5)};
}
Json affineJson(const Affine& m) { return Json(Json::Array{Json(m.a), Json(m.b), Json(m.c), Json(m.d), Json(m.e), Json(m.f)}); }
Json smartJson(const Smart& s) {  // what it holds is saved beside this (treeToJson)
    Json j = Json::object(), list = Json::array();
    j["source"] = Json(static_cast<double>(s.source));
    if (!s.file.empty()) j["file"] = Json(s.file);
    j["on"] = Json(s.filtersOn);
    if (s.inside) { j["width"] = Json(s.inside->width); j["height"] = Json(s.inside->height); }
    if (s.mask) j["masked"] = Json(true);
    if (!s.bends.empty()) {
        Json bends = Json::array();
        for (const Smart::Bent& b : s.bends) { Json k = bendToJson(b.by); k["before"] = affineJson(b.before); bends.push(std::move(k)); }
        j["bends"] = std::move(bends);
    }
    for (const SmartFilter& f : s.filters) {
        Json k = Json::object();
        k["command"] = Json(f.command); k["label"] = Json(f.label); k["args"] = f.args; k["on"] = Json(f.on); k["opacity"] = Json(f.opacity); k["blend"] = Json(std::string(blendPsdKey(f.blend)));
        list.push(std::move(k));
    }
    j["filters"] = std::move(list);
    return j;
}

Json settings(const Layer& l, bool whole) {
    Json j = Json::object();
    j["kind"] = Json(kKinds[static_cast<size_t>(l.kind)]);
    j["name"] = Json(l.name);
    j["visible"] = Json(l.visible); j["locked"] = Json(l.locked); j["lockAlpha"] = Json(l.lockAlpha);
    j["clipped"] = Json(l.clipped); j["open"] = Json(l.open);
    if (!l.clipsTogether) j["clipsTogether"] = Json(false);
    if (!l.shapes) j["shapes"] = Json(false);
    if (l.blending) j["blending"] = blendingJson(*l.blending);
    if (l.background) j["background"] = Json(true);
    if (l.knockout != Node::Knockout::None) j["knockout"] = Json(l.knockout == Node::Knockout::Deep ? "deep" : "shallow");
    j["opacity"] = Json(l.opacity); j["fill"] = Json(l.fill); j["blend"] = Json(std::string(blendPsdKey(l.blend)));
    if (l.kind == Kind::Adjustment) j["adjust"] = adjustJson(l.adjust, whole);
    if (l.kind == Kind::Text) j["text"] = textJson(l.text);
    if (l.kind == Kind::Shape) j["shape"] = shapeJson(l.shape, whole);
    if (l.smart) j["smart"] = smartJson(*l.smart);
    if (l.effects) j["effects"] = effectsJson(*l.effects);
    for (const auto& [key, from] : {std::pair{"mask", &l.mask}, std::pair{"outline", &l.outline}}) {
        if (!*from || (!whole && from == &l.outline)) continue;
        Json m = Json::object();
        m["enabled"] = Json((*from)->enabled); m["linked"] = Json((*from)->linked); m["density"] = Json((*from)->density); m["feather"] = Json((*from)->feather);
        j[key] = std::move(m);
    }
    return j;
}
void readSettings(const Json& j, Layer& l) {
    const Args a{j};
    const auto kind = std::ranges::find(kKinds, a.text("kind"));
    l.kind = kind == kKinds.end() ? Kind::Pixel : static_cast<Kind>(kind - kKinds.begin());
    l.name = a.text("name");
    l.visible = a.flag("visible", true); l.locked = a.flag("locked"); l.lockAlpha = a.flag("lockAlpha");
    l.clipped = a.flag("clipped"); l.open = a.flag("open", true);
    l.clipsTogether = a.flag("clipsTogether", true);
    l.shapes = a.flag("shapes", true);
    if (a.has("blending") && a.j.at("blending").isObject()) l.blending = blendingFrom(a.j.at("blending"), {});
    l.background = a.flag("background");
    l.knockout = a.text("knockout") == "deep" ? Node::Knockout::Deep : a.text("knockout") == "shallow" ? Node::Knockout::Shallow : Node::Knockout::None;
    l.opacity = std::clamp(a.f("opacity", 1), 0.0f, 1.0f); l.fill = std::clamp(a.f("fill", 1), 0.0f, 1.0f);
    l.blend = blendFromPsdKey(a.text("blend"));
    if (l.blend == Blend::PassThrough && l.kind != Kind::Group) l.blend = Blend::Normal;
    if (l.kind == Kind::Adjustment) {
        l.adjust = adjustmentFrom(Args{j.at("adjust")}, {});
        l.adjuster = std::make_shared<Adjuster>(l.adjust);
    }
    if (l.kind == Kind::Text) l.text = textFrom(Args{j.at("text")}, {});
    if (l.kind == Kind::Shape) l.shape = shapeFrom(Args{j.at("shape")}, {});
    if (a.has("effects") && l.kind != Kind::Adjustment)
        if (Effects e = effectsFrom(j.at("effects")); !e.list.empty()) l.effects = std::make_shared<const Effects>(std::move(e));
}
template <typename Fn>  // of(name, channels): one of the document's rasters, or none
std::shared_ptr<const Smart> smartFrom(const Json& j, State inside, Fn&& of) {
    Smart s;
    const Args a{j};
    s.source = static_cast<uint32_t>(std::clamp(a.num("source"), 0.0, 4294967295.0));
    s.file = a.text("file");
    s.filtersOn = a.flag("on", true);
    s.look = of("look", 4);
    s.mask = of("mask", 1);
    s.maskX = a.i("maskX");
    s.maskY = a.i("maskY");
    for (const Json& e : j.at("bends").asArray())
        if (Bend b = bendFromJson(e); s.bends.size() < 8 && b.w > 0 && b.h > 0) s.bends.push_back({affineFrom(e.at("before")), std::move(b)});
    if (j.at("filters").isArray())
        for (const Json& e : j.at("filters").asArray()) {
            if (!e.isObject() || s.filters.size() == 100) break;
            const Args k{e};
            const Blend b = blendFromPsdKey(k.text("blend"));
            s.filters.push_back({k.text("command"), k.text("label"), e.at("args").isObject() ? e.at("args") : Json::object(), k.flag("on", true), b == Blend::PassThrough ? Blend::Normal : b, std::clamp(k.f("opacity", 1), 0.0f, 1.0f)});
        }
    if (!s.look) s.look = Document::lookOf(inside);
    s.inside = std::make_shared<const State>(std::move(inside));
    return std::make_shared<const Smart>(std::move(s));
}
Json guidesToJson(const std::vector<Guide>& guides) {
    Json a = Json::array();
    for (const Guide& g : guides) {
        Json j = Json::object();
        j["way"] = Json(g.vertical ? "vertical" : "horizontal");
        j["at"] = Json(g.at);
        a.push(std::move(j));
    }
    return a;
}
} // namespace

Json describe(const Document& doc) {
    const State& s = doc.state();
    Json out = Json::object();
    out["width"] = Json(s.width);
    out["ppi"] = Json(s.ppi);
    out["height"] = Json(s.height);
    const auto list = [&](const auto& self, const std::vector<Layer>& layers) -> Json {
        Json arr = Json::array();
        for (size_t i = layers.size(); i-- > 0;) {
            const Layer& l = layers[i];
            Json j = settings(l, false);
            j["id"] = Json(static_cast<double>(l.id));
            j["index"] = Json(static_cast<int>(i));
            if (l.kind == Kind::Group) j["children"] = self(self, l.children);
            arr.push(std::move(j));
        }
        return arr;
    };
    out["layers"] = list(list, s.layers);
    Json shots = Json::array();
    for (const std::string& n : doc.snapshots()) shots.push(Json(n));
    out["snapshots"] = std::move(shots);
    out["historySource"] = Json(Json::Array{Json(doc.historyFrom()[0]), Json(doc.historyFrom()[1])});
    if (!s.guides.empty()) out["guides"] = guidesToJson(s.guides);
    Json sel = Json::array();
    for (const LayerId id : s.selected) sel.push(Json(static_cast<double>(id)));
    out["selected"] = std::move(sel);
    const Layer* a = doc.active();
    out["active"] = Json(a ? static_cast<double>(a->id) : 0.0);
    if (a) out["bounds"] = boxJson(doc.bounds(a->id));
    out["onMask"] = Json(s.onMask);
    out["selection"] = s.selection ? boxJson(doc.selectionBox()) : Json();
    Json h = Json::array();
    for (std::string& l : doc.historyLabels()) h.push(Json(std::move(l)));
    out["history"] = std::move(h);
    out["historyIndex"] = Json(static_cast<int>(doc.historyIndex()));
    out["dirty"] = Json(doc.dirty());
    return out;
}

std::vector<Filter> filtersFromJson(const Json& j) {
    std::vector<Filter> all;
    if (!j.isObject() || !j.at("effects").isArray()) return all;
    const Args shared{j};
    for (const Json& e : j.at("effects").asArray()) {
        const Args a{e};
        if (!a.flag("on", true)) continue;
        if (all.size() == 64) break;
        all.push_back(filterFrom(a));
        if (!a.has("front")) all.back().front = shared.colour("front", all.back().front);
        if (!a.has("back")) all.back().back = shared.colour("back", all.back().back);
        if (!a.has("seed")) all.back().seed = static_cast<uint32_t>(std::clamp(shared.num("seed", 1), 0.0, 4294967295.0));
    }
    return all;
}
Json describeFilters() {
    Json all = Json::array();
    for (const FilterType& t : filterTypes()) {
        Json j = Json::object();
        j["id"] = Json(std::string(t.id));
        j["label"] = Json(std::string(t.label));
        Json values = Json::array();
        for (const FilterValue& v : t.values) {
            Json k = Json::object();
            k["name"] = Json(std::string(v.name));
            k["label"] = Json(std::string(v.label));
            if (v.choices.empty()) {
                k["min"] = Json(v.min);
                k["max"] = Json(v.max);
                k["start"] = Json(v.start);
                k["unit"] = Json(std::string(v.unit));
            } else {
                Json list = Json::array();
                for (const auto& c : v.choices) list.push(Json(Json::Array{Json(std::string(c.id)), Json(std::string(c.label))}));
                k["choices"] = std::move(list);
                if (v.start > 0) k["start"] = Json(std::string(v.choices[static_cast<size_t>(v.start)].id));
            }
            values.push(std::move(k));
        }
        if (!t.group.empty()) j["group"] = Json(std::string(t.group));
        j["values"] = std::move(values);
        all.push(std::move(j));
    }
    return all;
}

Json describeAdjustments() {
    Json out = Json::array();
    for (const AdjustType& t : adjustmentTypes()) {
        Json j = Json::object(), values = Json::array();
        j["id"] = Json(std::string(t.id)); j["label"] = Json(std::string(t.label)); j["icon"] = Json(std::string(t.icon));
        for (const AdjustValue& v : t.values) {
            Json k = Json::object();
            k["name"] = Json(std::string(v.name)); k["label"] = Json(std::string(v.label)); k["unit"] = Json(std::string(v.unit));
            k["min"] = Json(v.min); k["max"] = Json(v.max); k["start"] = Json(v.start);
            if (!v.channel.empty()) k["channel"] = Json(std::string(v.channel));
            values.push(std::move(k));
        }
        j["values"] = std::move(values);
        j["colours"] = Json(t.extra == AdjustType::Extra::TwoColours ? 2 : t.extra == AdjustType::Extra::OneColour ? 1 : 0);
        j["curve"] = Json(t.extra == AdjustType::Extra::Curve);
        j["table"] = Json(t.extra == AdjustType::Extra::Table);
        if (!t.parts.empty()) {  // what a value's channel can be, and what the ones without one are for
            Json parts = Json::array();
            if (!t.whole.empty()) parts.push(Json(Json::Array{Json(""), Json(std::string(t.whole))}));
            for (const auto& [id, label] : t.parts) parts.push(Json(Json::Array{Json(std::string(id)), Json(std::string(label))}));
            j["parts"] = std::move(parts);
        }
        out.push(std::move(j));
    }
    return out;
}

// ---------------------------------------------------------------- saving

Json treeToJson(const State& state, std::vector<std::shared_ptr<const Raster>>& rasters) {
    const auto number = [&](const std::shared_ptr<const Raster>& r) {
        if (!r) return Json(-1);
        const auto it = std::ranges::find(rasters, r);
        if (it != rasters.end()) return Json(static_cast<int>(it - rasters.begin()));
        rasters.push_back(r);
        return Json(static_cast<int>(rasters.size()) - 1);
    };
    const auto list = [&](const auto& self, const std::vector<Layer>& layers) -> Json {
        Json arr = Json::array();
        for (const Layer& l : layers) {
            Json j = settings(l, true);
            j["pixels"] = number(l.pixels);
            j["x"] = Json(l.x);
            j["y"] = Json(l.y);
            for (const auto& [key, from] : {std::pair{"mask", &l.mask}, std::pair{"outline", &l.outline}}) {
                if (!*from) continue;
                j[key]["pixels"] = number((*from)->grey);
                j[key]["x"] = Json((*from)->x);
                j[key]["y"] = Json((*from)->y);
            }
            if (l.kind == Kind::Text || l.kind == Kind::Shape || l.smart) j["at"] = affineJson(l.at);
            if (l.smart) {
                j["smart"]["inside"] = treeToJson(*l.smart->inside, rasters);
                j["smart"]["look"] = number(l.smart->look);
                if (l.smart->mask) { j["smart"]["mask"] = number(l.smart->mask); j["smart"]["maskX"] = Json(l.smart->maskX); j["smart"]["maskY"] = Json(l.smart->maskY); }
            }
            if (l.kind == Kind::Group) j["children"] = self(self, l.children);
            arr.push(std::move(j));
        }
        return arr;
    };
    Json out = Json::object();
    out["format"] = Json("effectdraft-photo");
    out["version"] = Json(1);
    out["width"] = Json(state.width);
    if (state.ppi != 72) out["ppi"] = Json(state.ppi);
    out["height"] = Json(state.height);
    out["layers"] = list(list, state.layers);
    if (!state.guides.empty()) out["guides"] = guidesToJson(state.guides);
    return out;
}

namespace {
constexpr int kNested = 12;  // smart objects inside smart objects
Result<State> treeAt(const Json& j, const std::vector<std::shared_ptr<const Raster>>& rasters, int nested);
}  // namespace
Result<State> treeFromJson(const Json& j, const std::vector<std::shared_ptr<const Raster>>& rasters) { return treeAt(j, rasters, 0); }
namespace {
Result<State> treeAt(const Json& j, const std::vector<std::shared_ptr<const Raster>>& rasters, int nested) {
    if (!j.isObject() || j.at("format").asString() != "effectdraft-photo") return makeError("not a FotoDraft document");
    if (j.at("version").asNumber() > 1) return makeError("the document was made by a newer version of FotoDraft");
    State s;
    const Args top{j};
    s.width = top.i("width");
    s.height = top.i("height");
    s.ppi = std::clamp(top.f("ppi", 72), 1.0f, 30000.0f);
    if (s.width < 1 || s.height < 1 || s.width > 300000 || s.height > 300000) return makeError("the document has no valid size");
    if (j.contains("guides") && j.at("guides").isArray())
        for (const Json& g : j.at("guides").asArray())
            if (g.isObject() && s.guides.size() < Document::kGuides) s.guides.push_back({g.at("way").asString() != "horizontal", Args{g}.f("at")});
    std::string bad;
    int count = 0;
    const auto raster = [&](const Json& n, int channels) -> std::shared_ptr<const Raster> {
        const double i = n.asNumber(-1);
        if (i < 0) return nullptr;
        if (i >= static_cast<double>(rasters.size()) || rasters[static_cast<size_t>(i)]->channels() != channels) { bad = "the document's pixels are damaged"; return nullptr; }
        return rasters[static_cast<size_t>(i)];
    };
    const auto list = [&](const auto& self, const Json& arr, int depth) -> std::vector<Layer> {
        std::vector<Layer> out;
        if (!arr.isArray()) return out;
        if (depth > 100) { bad = "the document's groups are nested too deeply"; return out; }
        for (const Json& e : arr.asArray()) {
            if (++count > 100000 || !e.isObject()) { bad = "the document's layers are damaged"; break; }
            Layer l;
            readSettings(e, l);
            const Args a{e};
            l.x = a.i("x");
            l.y = a.i("y");
            if (l.kind != Kind::Group && l.kind != Kind::Adjustment) {
                l.pixels = raster(e.at("pixels"), 4);
                if (!l.pixels) l.pixels = std::make_shared<const Raster>(4);
            }
            for (const auto& [key, into] : {std::pair{"mask", &l.mask}, std::pair{"outline", &l.outline}}) {
                if (!e.at(key).isObject()) continue;
                const Json& m = e.at(key);
                const Args k{m};
                LayerMask mask;
                mask.grey = raster(m.at("pixels"), 1);
                mask.x = k.i("x"); mask.y = k.i("y");
                mask.enabled = k.flag("enabled", true); mask.linked = k.flag("linked", true);
                mask.density = std::clamp(k.f("density", 1), 0.0f, 1.0f);
                mask.feather = std::clamp(k.f("feather", 0), 0.0f, 1000.0f);
                if (mask.grey) *into = std::move(mask);
            }
            l.at = affineFrom(e.at("at"));
            if (l.kind == Kind::Group) l.children = self(self, e.at("children"), depth + 1);
            if (l.kind == Kind::Smart) {  // one that cannot be read is still the picture it was
                auto inside = nested < kNested ? treeAt(e.at("smart").at("inside"), rasters, nested + 1) : Result<State>(makeError("nested too deeply"));
                if (!inside) l.kind = Kind::Pixel;
                else l.smart = smartFrom(e.at("smart"), std::move(*inside), [&](const char* key, int channels) { return e.at("smart").contains(key) ? raster(e.at("smart").at(key), channels) : nullptr; });
            }
            out.push_back(std::move(l));
        }
        return out;
    };
    s.layers = list(list, j.at("layers"), 0);
    if (!bad.empty()) return makeError(bad);
    return s;
}

void put32(std::vector<uint8_t>& o, uint32_t v) {
    for (int s = 0; s < 32; s += 8) o.push_back(static_cast<uint8_t>(v >> s));
}
uint32_t get32(std::span<const uint8_t> b, size_t at) {
    return b[at] | uint32_t{b[at + 1]} << 8 | uint32_t{b[at + 2]} << 16 | uint32_t{b[at + 3]} << 24;
}
constexpr size_t kPlane = static_cast<size_t>(Raster::kTile) * Raster::kTile;
} // namespace

std::vector<uint8_t> pack(const Raster& r) {
    std::vector<uint8_t> o{'E', 'D', 'R', '1', static_cast<uint8_t>(r.channels()), r.outside(), 0, 0};
    put32(o, static_cast<uint32_t>(r.tileCount()));
    std::vector<uint8_t> plane(kPlane);
    r.eachTile([&](int tx, int ty, std::span<const uint8_t> px) {
        put32(o, static_cast<uint32_t>(tx));
        put32(o, static_cast<uint32_t>(ty));
        const size_t length = o.size();
        put32(o, 0);
        for (int c = 0; c < r.channels(); ++c) {
            for (size_t i = 0; i < kPlane; ++i) plane[i] = px[i * static_cast<size_t>(r.channels()) + static_cast<size_t>(c)];
            // Runs: n < 128 is n + 1 bytes as they are; else the next byte 257 - n times.
            for (size_t i = 0; i < kPlane;) {
                size_t run = 1;
                while (i + run < kPlane && run < 128 && plane[i + run] == plane[i]) ++run;
                if (run >= 3) {
                    o.push_back(static_cast<uint8_t>(257 - run));
                    o.push_back(plane[i]);
                    i += run;
                    continue;
                }
                size_t j = i;
                while (j < kPlane && j - i < 128 && !(j + 2 < kPlane && plane[j] == plane[j + 1] && plane[j] == plane[j + 2])) ++j;
                o.push_back(static_cast<uint8_t>(j - i - 1));
                o.insert(o.end(), plane.begin() + static_cast<std::ptrdiff_t>(i), plane.begin() + static_cast<std::ptrdiff_t>(j));
                i = j;
            }
        }
        const auto size = static_cast<uint32_t>(o.size() - length - 4);
        for (int s = 0; s < 4; ++s) o[length + static_cast<size_t>(s)] = static_cast<uint8_t>(size >> (8 * s));
    });
    return o;
}

Result<Raster> unpack(std::span<const uint8_t> b) {
    const auto damaged = [] { return makeError("the layer's pixels are damaged"); };
    if (b.size() < 12 || b[0] != 'E' || b[1] != 'D' || b[2] != 'R' || b[3] != '1' || (b[4] != 1 && b[4] != 4)) return damaged();
    const int ch = b[4];
    Raster out(ch, b[5]);
    const uint32_t count = get32(b, 8);
    size_t at = 12;
    if (count > (b.size() - at) / 12) return damaged();
    std::vector<uint8_t> px(kPlane * static_cast<size_t>(ch));
    for (uint32_t t = 0; t < count; ++t) {
        if (b.size() - at < 12) return damaged();
        const int tx = static_cast<int>(get32(b, at)), ty = static_cast<int>(get32(b, at + 4));
        const size_t size = get32(b, at + 8);
        at += 12;
        if (size > b.size() - at || std::abs(static_cast<int64_t>(tx)) > 100000 || std::abs(static_cast<int64_t>(ty)) > 100000) return damaged();
        const size_t end = at + size;
        for (int c = 0; c < ch; ++c)
            for (size_t i = 0; i < kPlane;) {
                if (at >= end) return damaged();
                const uint8_t n = b[at++];
                const size_t many = n < 128 ? n + 1u : 257u - n;
                if (i + many > kPlane || (n < 128 ? many : 1) > end - at) return damaged();
                for (size_t k = 0; k < many; ++k) px[(i + k) * static_cast<size_t>(ch) + static_cast<size_t>(c)] = b[at + (n < 128 ? k : 0)];
                at += n < 128 ? many : 1;
                i += many;
            }
        at = end;
        out.setTile(tx, ty, px);
    }
    return out;
}

} // namespace qd::photo
