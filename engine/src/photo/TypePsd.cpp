// .psd type layers. A descriptor holds the words, and beside them a text in a language of its own ("engine data":
// /Name value pairs in << >>, lists in [ ], words as UTF-16 in brackets) says how every letter and paragraph looks.
#include "TypePsd.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "PsdOut.h"
#include "qd/core/Json.h"
#include "qd/interop/PsdDescriptor.h"
#include "qd/photo/Type.h"

namespace qd::photo {
namespace {

std::string utf8(char32_t c) {
    std::string s;
    if (c < 0x80) s += static_cast<char>(c);
    else if (c < 0x800) { s += static_cast<char>(0xC0 | (c >> 6)); s += static_cast<char>(0x80 | (c & 63)); }
    else if (c < 0x10000) { s += static_cast<char>(0xE0 | (c >> 12)); s += static_cast<char>(0x80 | (c >> 6 & 63)); s += static_cast<char>(0x80 | (c & 63)); }
    else { s += static_cast<char>(0xF0 | (c >> 18)); s += static_cast<char>(0x80 | (c >> 12 & 63)); s += static_cast<char>(0x80 | (c >> 6 & 63)); s += static_cast<char>(0x80 | (c & 63)); }
    return s;
}
std::vector<char32_t> lettersIn(std::string_view s) {
    std::vector<char32_t> out;
    for (size_t i = 0; i < s.size();) {
        const auto b = static_cast<uint8_t>(s[i++]);
        const int more = b < 0x80 ? 0 : b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
        char32_t c = more == 0 ? b : more == 1 ? b & 0x1Fu : more == 2 ? b & 0x0Fu : b & 0x07u;
        for (int k = 0; k < more && i < s.size(); ++k) c = c << 6 | (static_cast<uint8_t>(s[i++]) & 0x3Fu);
        out.push_back(c);
    }
    return out;
}

// ---- the engine data, read
class Reader {
public:
    explicit Reader(std::string_view s) : m_s(s) {}
    Json value(int depth = 0) {
        space();
        if (depth > 40 || m_at >= m_s.size() || ++m_count > 400000) { m_at = m_s.size(); return {}; }
        if (m_s.substr(m_at, 2) == "<<") {
            m_at += 2;
            Json j = Json::object();
            for (;;) {
                space();
                if (m_at >= m_s.size() || m_s.substr(m_at, 2) == ">>") { m_at = std::min(m_at + 2, m_s.size()); return j; }
                if (m_s[m_at] != '/') { ++m_at; continue; }
                const std::string key = word();
                j[key] = value(depth + 1);
            }
        }
        const char c = m_s[m_at];
        if (c == '[') {
            ++m_at;
            Json j = Json::array();
            for (;;) {
                space();
                if (m_at >= m_s.size() || m_s[m_at] == ']') { m_at = std::min(m_at + 1, m_s.size()); return j; }
                const size_t was = m_at;
                j.push(value(depth + 1));
                if (m_at == was) ++m_at;
            }
        }
        if (c == '(') return Json(words());
        if (c == '/') return Json(word());
        const size_t from = m_at;
        while (m_at < m_s.size() && !blank(m_s[m_at]) && m_s[m_at] != ']' && m_s[m_at] != '>' && m_s[m_at] != '/' && m_s[m_at] != '[') ++m_at;
        const std::string w(m_s.substr(from, m_at - from));
        if (w == "true" || w == "false") return Json(w == "true");
        const double v = std::strtod(w.c_str(), nullptr);
        return Json(std::isfinite(v) ? v : 0.0);
    }

private:
    static bool blank(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\0'; }
    void space() { while (m_at < m_s.size() && blank(m_s[m_at])) ++m_at; }
    std::string word() { const size_t from = ++m_at; while (m_at < m_s.size() && !blank(m_s[m_at]) && std::string_view("/<>[]()").find(m_s[m_at]) == std::string_view::npos) ++m_at; return std::string(m_s.substr(from, m_at - from)); }
    std::string words() {
        std::vector<uint8_t> b;
        for (++m_at; m_at < m_s.size() && m_s[m_at] != ')'; ++m_at) { if (m_s[m_at] == '\\' && m_at + 1 < m_s.size()) ++m_at; b.push_back(static_cast<uint8_t>(m_s[m_at])); }
        ++m_at;
        std::string out;
        if (b.size() < 2 || b[0] != 0xFE || b[1] != 0xFF) return {b.begin(), b.end()};
        for (size_t i = 2; i + 1 < b.size(); i += 2) {
            char32_t c = static_cast<char32_t>(b[i] << 8 | b[i + 1]);
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < b.size()) { c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<char32_t>(b[i + 2] << 8 | b[i + 3]) - 0xDC00); i += 2; }
            out += utf8(c);
        }
        return out;
    }
    std::string_view m_s;
    size_t m_at = 0;
    int m_count = 0;
};

// ---- and written
class Writer {
public:
    std::string s = "\n\n<<\n";
    void open(std::string_view key) { line(); s += '/'; s += key; s += '\n'; line(); s += "<<\n"; ++m_deep; }
    void shut() { --m_deep; line(); s += ">>\n"; }
    void item() { line(); s += "<<\n"; ++m_deep; }
    void list(std::string_view key) { line(); s += '/'; s += key; s += " [\n"; ++m_deep; }
    void listEnd() { --m_deep; line(); s += "]\n"; }
    void whole(std::string_view k, long v) { name(k); s += std::to_string(v) + "\n"; }
    void real(std::string_view k, double v) { name(k); s += number(v) + "\n"; }
    void flag(std::string_view k, bool v) { name(k); s += v ? "true\n" : "false\n"; }
    void reals(std::string_view k, std::initializer_list<double> v) { name(k); s += "["; for (const double x : v) s += " " + number(x); s += " ]\n"; }
    void counts(std::string_view k, const std::vector<size_t>& v) { name(k); s += "["; for (const size_t x : v) s += " " + std::to_string(x); s += " ]\n"; }
    void words(std::string_view k, std::string_view utf8_) {
        name(k);
        s += "(\xFE\xFF";
        const auto put = [&](uint32_t b) { const char c = static_cast<char>(b); if (c == '(' || c == ')' || c == '\\') s += '\\'; s += c; };
        for (char32_t c : lettersIn(utf8_)) {
            if (c >= 0x10000) { c -= 0x10000; const uint32_t hi = 0xD800 | (c >> 10); put(hi >> 8); put(hi & 255); c = 0xDC00 | (c & 0x3FF); }
            put(c >> 8);
            put(c & 255);
        }
        s += ")\n";
    }
    std::string end() { s += ">>"; return std::move(s); }

private:
    void line() { s.append(static_cast<size_t>(m_deep), '\t'); }
    void name(std::string_view k) { line(); s += '/'; s += k; s += ' '; }
    static std::string number(double v) {
        std::array<char, 48> b{};
        std::snprintf(b.data(), b.size(), "%.5f", std::isfinite(v) ? v : 0.0);
        std::string t = b.data();
        std::ranges::replace(t, ',', '.');  // whatever the machine's language writes
        while (t.ends_with('0') && !t.ends_with(".0")) t.pop_back();
        return t;
    }
    int m_deep = 1;
};

const Json& at(const Json& j, std::initializer_list<const char*> way) {
    const Json* p = &j;
    for (const char* k : way) p = &p->at(k);
    return *p;
}
const Json& first(const Json& list) { static const Json none; return list.isArray() && !list.asArray().empty() ? list.asArray().front() : none; }
double limited(const Json& j, const char* k, double without, double lo, double hi) { const double v = j.at(k).asNumber(without); return std::isfinite(v) ? std::clamp(v, lo, hi) : without; }

Colour colourOf(const Json& c, Colour without) {
    const auto& v = c.at("Values").asArray();
    const auto part = [&](size_t i) { return i < v.size() ? std::clamp(v[i].asNumber(), 0.0, 1.0) : 0.0; };
    const auto byte = [](double x) { return static_cast<uint8_t>(std::lround(x * 255)); };
    switch (static_cast<int>(c.at("Type").asNumber(-1))) {
    case 0: return {byte(part(1)), byte(part(1)), byte(part(1)), byte(part(0))};
    case 1: return {byte(part(1)), byte(part(2)), byte(part(3)), byte(part(0))};
    case 2: return {byte((1 - part(1)) * (1 - part(4))), byte((1 - part(2)) * (1 - part(4))), byte((1 - part(3)) * (1 - part(4))), byte(part(0))};
    default: return without;
    }
}

void lookOf(const Json& s, const std::vector<TextLook>& fonts, double scale, TextLook& l) {
    if (s.contains("Font")) {
        const double n = s.at("Font").asNumber();
        if (n >= 0 && n < static_cast<double>(fonts.size())) { const TextLook& f = fonts[static_cast<size_t>(n)]; l.family = f.family; l.weight = f.weight; l.italic = f.italic; }
    }
    if (s.contains("FontSize")) l.size = static_cast<float>(std::clamp(s.at("FontSize").asNumber() * scale, 0.5, 5000.0));
    if (s.contains("AutoLeading") && s.at("AutoLeading").asBool()) l.pitch = 0;
    else if (s.contains("Leading")) l.pitch = static_cast<float>(std::clamp(s.at("Leading").asNumber() * scale, 0.01, 5000.0));
    l.wide = static_cast<float>(limited(s, "HorizontalScale", l.wide, 0.01, 10));
    l.high = static_cast<float>(limited(s, "VerticalScale", l.high, 0.01, 10));
    l.tracking = static_cast<float>(limited(s, "Tracking", l.tracking, -1000, 10000));
    if (s.contains("BaselineShift")) l.raise = static_cast<float>(std::clamp(s.at("BaselineShift").asNumber() * scale, -5000.0, 5000.0));
    if (s.contains("AutoKerning")) l.kerning = s.at("AutoKerning").asBool() ? TextLook::Kerning::Metrics : TextLook::Kerning::None;
    if (s.contains("Kerning") && !s.at("AutoKerning").asBool(true)) l.kern = static_cast<float>(limited(s, "Kerning", 0, -1000, 10000));
    if (s.contains("FillColor")) l.colour = colourOf(s.at("FillColor"), l.colour);
    l.bolder = s.at("FauxBold").asBool(l.bolder);
    l.slanted = s.at("FauxItalic").asBool(l.slanted);
    l.underline = s.at("Underline").asBool(l.underline);
    l.struck = s.at("Strikethrough").asBool(l.struck);
    if (s.contains("FontCaps")) { const int c = static_cast<int>(s.at("FontCaps").asNumber()); l.caps = c == 1 ? TextLook::Caps::Small : c == 2 ? TextLook::Caps::All : TextLook::Caps::Asis; }
    if (s.contains("FontBaseline")) { const int c = static_cast<int>(s.at("FontBaseline").asNumber()); l.script = c == 1 ? TextLook::Script::Super : c == 2 ? TextLook::Script::Sub : TextLook::Script::Normal; }
    if (s.contains("HindiNumbers") && s.at("HindiNumbers").asBool()) l.digits = TextLook::Digits::Arabic;
    std::string f;
    const auto add = [&](const char* t) { f += (f.empty() ? "" : " ") + std::string(t); };
    if (!s.at("Ligatures").asBool(true)) add("-liga");
    if (!s.at("ContextualLigatures").asBool(true)) add("-calt");
    if (s.at("DLigatures").asBool(false)) add("dlig");
    if (s.at("Swash").asBool(false)) add("swsh");
    if (s.at("StylisticAlternates").asBool(false)) add("salt");
    if (s.at("Titling").asBool(false)) add("titl");
    if (s.at("Ordinals").asBool(false)) add("ordn");
    if (s.at("Fractions").asBool(false)) add("frac");
    if (s.at("OldStyle").asBool(false)) add("onum");
    l.features = f;
}
bool rightToLeft(const std::vector<char32_t>& t, size_t from) {
    for (size_t i = from; i < t.size() && t[i] != U'\n'; ++i) {
        const char32_t c = t[i];
        if ((c >= 0x0590 && c <= 0x08FF && !(c >= 0x0660 && c <= 0x0669)) || (c >= 0xFB1D && c <= 0xFEFC)) return true;
        if ((c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z') || (c >= 0xC0 && c < 0x590)) return false;
    }
    return false;
}

constexpr std::array<std::pair<const char*, const char*>, 16> kWarpWords{{{"none", "warpNone"}, {"arc", "warpArc"}, {"arcLower", "warpArcLower"}, {"arcUpper", "warpArcUpper"}, {"arch", "warpArch"}, {"bulge", "warpBulge"}, {"shellLower", "warpShellLower"}, {"shellUpper", "warpShellUpper"},
                                                                          {"flag", "warpFlag"}, {"wave", "warpWave"}, {"fish", "warpFish"}, {"rise", "warpRise"}, {"fisheye", "warpFisheye"}, {"inflate", "warpInflate"}, {"squeeze", "warpSqueeze"}, {"twist", "warpTwist"}}};

double f64(std::span<const uint8_t> b, size_t at_) { uint64_t v = 0; for (size_t i = 0; i < 8; ++i) v = v << 8 | b[at_ + i]; return std::bit_cast<double>(v); }

// The first baseline stands this far under the top of the text, as it is set here.
float baselineOf(const TextSpec& t) { auto set = setText(t, 1, false); return set && !set->lines.empty() ? set->lines.front().baseline : t.size * 0.8f; }
}  // namespace

bool textFromPsd(std::span<const uint8_t> b, double ppi, TextSpec& out, Affine& place, std::vector<std::string>& missing) {
    if (b.size() < 60 || b[0] != 0 || b[1] != 1) return false;
    std::array<double, 6> m{};
    for (size_t i = 0; i < 6; ++i) { m[i] = f64(b, 2 + i * 8); if (!std::isfinite(m[i]) || std::fabs(m[i]) > 1e6) return false; }
    auto d = psd::readDescriptor(b.subspan(56));
    if (!d || !d->isObject() || !d->at("EngineData").isString()) return false;
    const std::string raw = d->at("EngineData").asString();
    const Json e = Reader(raw).value();
    const Json &engine = e.at("EngineDict"), &from = e.at("ResourceDict");
    std::string words = at(engine, {"Editor", "Text"}).asString();
    if (words.ends_with('\r')) words.pop_back();  // one always ends it
    if (words.empty()) return false;
    std::ranges::replace(words, '\r', '\n');
    for (size_t i; (i = words.find('\x03')) != std::string::npos;) words.replace(i, 1, "\u2028");  // a line broken by hand inside a paragraph

    // The matrix keeps turning and leaning; how large it makes the text belongs to the letters.
    const double scale = std::sqrt(std::fabs(m[0] * m[3] - m[1] * m[2]));
    if (!(scale > 1e-4)) return false;
    TextSpec t;
    t.text = words;
    std::vector<TextLook> fonts;
    std::vector<std::string> strangers;
    for (const Json& f : from.at("FontSet").asArray()) {
        TextLook l;
        const std::string name = f.at("Name").asString();
        if (!fontNamed(name, l)) strangers.push_back(l.family);
        fonts.push_back(std::move(l));
    }
    TextLook plain;
    const double point = std::clamp(ppi, 1.0, 10000.0) / 72 * scale;
    plain.size = static_cast<float>(12 * point);
    if (!fonts.empty()) { plain.family = fonts.front().family; plain.weight = fonts.front().weight; }
    const auto sheet = [&](const Json& set, const Json& which) -> const Json& { static const Json none; const auto& all = set.asArray(); const double n = which.asNumber(); return n >= 0 && n < static_cast<double>(all.size()) ? all[static_cast<size_t>(n)] : none; };
    lookOf(sheet(from.at("StyleSheetSet"), from.at("TheNormalStyleSheet")).at("StyleSheetData"), fonts, point, plain);

    const std::vector<char32_t> letters = lettersIn(words);
    std::vector<size_t> units(letters.size() + 1, 0);  // the file counts in UTF-16
    for (size_t i = 0; i < letters.size(); ++i) units[i + 1] = units[i] + (letters[i] >= 0x10000 ? 2 : 1);
    const auto letterAt = [&](size_t unit) { return static_cast<size_t>(std::ranges::lower_bound(units, unit) - units.begin()); };

    const Json& runs = engine.at("StyleRun");
    size_t unit = 0;
    bool any = false;
    std::vector<TextSpan> spans;
    for (size_t i = 0; i < runs.at("RunArray").asArray().size() && i < runs.at("RunLengthArray").asArray().size(); ++i) {
        const auto n = static_cast<size_t>(std::clamp(runs.at("RunLengthArray").asArray()[i].asNumber(), 0.0, 1e7));
        TextSpan p{std::min(letterAt(unit), letters.size()), std::min(letterAt(unit + n), letters.size()), plain};
        lookOf(at(runs.at("RunArray").asArray()[i], {"StyleSheet", "StyleSheetData"}), fonts, scale, p.look);
        unit += n;
        if (!any) { static_cast<TextLook&>(t) = p.look; any = true; }  // the first says it for all, the others where they differ
        else if (p.begin < p.end && p.look != static_cast<const TextLook&>(t)) {
            if (!spans.empty() && spans.back().end == p.begin && spans.back().look == p.look) spans.back().end = p.end; else spans.push_back(std::move(p));
        }
    }
    if (!any) static_cast<TextLook&>(t) = plain;
    t.spans = std::move(spans);

    const Json& paras = engine.at("ParagraphRun");
    unit = 0;
    size_t at_ = 0;
    std::vector<TextPara> list;
    const Json& normal = sheet(from.at("ParagraphSheetSet"), from.at("TheNormalParagraphSheet")).at("Properties");
    float leading = 1.2f;
    for (size_t i = 0; i < paras.at("RunArray").asArray().size() && i < paras.at("RunLengthArray").asArray().size() && at_ <= letters.size(); ++i) {
        const Json& own = at(paras.at("RunArray").asArray()[i], {"ParagraphSheet", "Properties"});
        const auto num = [&](const char* k, double without) { return own.contains(k) ? own.at(k).asNumber(without) : normal.at(k).asNumber(without); };
        const auto px = [&](const char* k) { const double v = num(k, 0) * scale; return static_cast<float>(std::isfinite(v) ? std::clamp(v, -5000.0, 5000.0) : 0.0); };
        const size_t end = unit += static_cast<size_t>(std::clamp(paras.at("RunLengthArray").asArray()[i].asNumber(), 0.0, 1e7));
        while (at_ <= letters.size() && units[at_] < std::max<size_t>(end, 1)) {  // every paragraph that begins in it
            TextPara p;
            const bool rtl = rightToLeft(letters, at_);
            const int how = static_cast<int>(num("Justification", 0));
            p.align = how == 1 ? "right" : how == 2 ? "center" : "left";
            if (how == 3) p.fill = rtl ? TextPara::Fill::End : TextPara::Fill::Start;
            if (how == 4) p.fill = rtl ? TextPara::Fill::Start : TextPara::Fill::End;
            if (how == 5) p.fill = TextPara::Fill::Center;
            if (how == 6) p.fill = TextPara::Fill::All;
            p.first = px("FirstLineIndent"); p.left = px("StartIndent"); p.right = px("EndIndent"); p.before = px("SpaceBefore"); p.after = px("SpaceAfter");
            p.hyphens = own.contains("AutoHyphenate") ? own.at("AutoHyphenate").asBool() : normal.at("AutoHyphenate").asBool();
            if (list.empty()) leading = static_cast<float>(std::clamp(num("AutoLeading", 1.2), 0.1, 10.0));
            list.push_back(std::move(p));
            while (at_ < letters.size() && letters[at_] != U'\n') ++at_;
            ++at_;
            if (at_ > letters.size()) break;
        }
    }
    t.leading = leading;
    for (TextSpan& s : t.spans) s.look.leading = leading;
    if (!list.empty()) { t.para = list.front(); t.align = t.para.align; if (std::ranges::any_of(list, [&](const TextPara& p) { return p != list.front(); })) t.paras = std::move(list); }

    t.vertical = d->at("Ornt").asString() == "Vrtc";
    t.sharp = d->at("AntA").asString() == "Anno" || d->at("AntA").asString() == "antiAliasNone";
    Point corner{};
    const Json& shape = at(first(at(engine, {"Rendered", "Shapes", "Children"})), {"Cookie", "Photoshop"});
    if (shape.at("ShapeType").asNumber() == 1 && shape.at("BoxBounds").asArray().size() >= 4) {
        const auto v = [&](size_t i) { return static_cast<float>(std::clamp(shape.at("BoxBounds").asArray()[i].asNumber(), -1e5, 1e5)); };
        corner = {v(0), v(1)};
        t.boxWidth = static_cast<float>(std::max(1.0, (v(2) - v(0)) * scale));
        t.boxHeight = static_cast<float>(std::max(1.0, (v(3) - v(1)) * scale));
    }
    // The bend comes after the words' descriptor, which has no length of its own: it is looked for by its name.
    constexpr std::string_view mark = "warpStyle";
    if (const auto w = std::search(b.begin() + 56, b.end(), mark.begin(), mark.end()); w != b.end()) {
        for (auto i = static_cast<size_t>(w - b.begin()); i > 58; --i)  // back to the version its descriptor opens with
            if (b[i - 4] == 0 && b[i - 3] == 0 && b[i - 2] == 0 && b[i - 1] == 16) {
                if (auto k = psd::readDescriptor(b.subspan(i)); k && k->contains("warpStyle")) {
                    for (const auto& [ours, theirs] : kWarpWords) if (k->at("warpStyle").asString() == theirs) t.warp.style = ours;
                    const auto part = [&](const char* q) { return static_cast<float>(limited(*k, q, 0, -100, 100) / 100); };
                    t.warp.bend = part("warpValue"); t.warp.across = part("warpPerspective"); t.warp.down = part("warpPerspectiveOther"); t.warp.upright = k->at("warpRotate").asString() == "Vrtc";
                    if (t.warp.style == "none") t.warp = {};
                    break;
                }
            }
    }
    Affine turn;
    const auto clean = [](double v) { const double r = std::round(v); return std::fabs(v - r) < 1e-6 ? r : v; };  // upright is exactly upright
    turn.a = clean(m[0] / scale); turn.b = clean(m[1] / scale); turn.c = clean(m[2] / scale); turn.d = clean(m[3] / scale);
    const float down = t.boxWidth > 0 || t.vertical ? 0 : baselineOf(t);
    const double cx = corner.x * scale, cy = corner.y * scale - down;
    turn.e = m[4] + turn.a * cx + turn.c * cy;
    turn.f = m[5] + turn.b * cx + turn.d * cy;
    place = turn;
    const auto ask = [&](const std::string& family) { if (std::ranges::find(strangers, family) != strangers.end() && std::ranges::find(missing, family) == missing.end()) missing.push_back(family); };
    ask(t.family);
    for (const TextSpan& s : t.spans) ask(s.look.family);
    out = std::move(t);
    return true;
}

std::vector<uint8_t> textToPsd(const TextSpec& t, const Affine& place) {
    // The fonts it uses, by the names their files give them.
    std::vector<std::string> fonts{"AdobeInvisFont"};
    const auto font = [&](const TextLook& l) {
        const std::string name = postscriptName(l.family, l.weight, l.italic);
        const auto it = std::ranges::find(fonts, name);
        if (it != fonts.end()) return static_cast<long>(it - fonts.begin());
        fonts.push_back(name);
        return static_cast<long>(fonts.size()) - 1;
    };
    const auto look = [&](Writer& w, const TextLook& l) {
        const std::string f = " " + l.features + " ";
        const auto on = [&](const char* tag) { return f.find(std::string(" ") + tag) != std::string::npos; };
        w.open("StyleSheetData");
        w.whole("Font", font(l)); w.real("FontSize", l.size); w.flag("FauxBold", l.bolder); w.flag("FauxItalic", l.slanted);
        w.flag("AutoLeading", l.pitch <= 0); w.real("Leading", l.pitch > 0 ? l.pitch : l.size * l.leading); w.real("HorizontalScale", l.wide); w.real("VerticalScale", l.high);
        w.whole("Tracking", std::lround(l.tracking)); w.flag("AutoKerning", l.kerning != TextLook::Kerning::None && l.kern == 0); w.whole("Kerning", std::lround(l.kern)); w.real("BaselineShift", l.raise);
        w.whole("FontCaps", l.caps == TextLook::Caps::Small ? 1 : l.caps == TextLook::Caps::All ? 2 : 0); w.whole("FontBaseline", l.script == TextLook::Script::Super ? 1 : l.script == TextLook::Script::Sub ? 2 : 0);
        w.flag("Underline", l.underline); w.flag("Strikethrough", l.struck); w.flag("Ligatures", !on("-liga")); w.flag("DLigatures", on("dlig"));
        w.whole("BaselineDirection", 2); w.real("Tsume", 0); w.whole("StyleRunAlignment", 2); w.whole("Language", 0); w.flag("NoBreak", false);
        w.open("FillColor"); w.whole("Type", 1); w.reals("Values", {l.colour[3] / 255.0, l.colour[0] / 255.0, l.colour[1] / 255.0, l.colour[2] / 255.0}); w.shut();
        w.open("StrokeColor"); w.whole("Type", 1); w.reals("Values", {1, 0, 0, 0}); w.shut();
        w.flag("FillFlag", true); w.flag("StrokeFlag", false); w.flag("FillFirst", true); w.whole("YUnderline", 1); w.real("OutlineWidth", 1); w.whole("CharacterDirection", 0); w.flag("HindiNumbers", l.digits == TextLook::Digits::Arabic); w.whole("Kashida", 1); w.whole("DiacriticPos", 2);
        for (const auto& [name, tag] : std::initializer_list<std::pair<const char*, const char*>>{{"Swash", "swsh"}, {"StylisticAlternates", "salt"}, {"Titling", "titl"}, {"Ordinals", "ordn"}, {"Fractions", "frac"}, {"OldStyle", "onum"}}) if (on(tag)) w.flag(name, true);
        w.shut();
    };
    const std::vector<char32_t> letters = lettersIn(t.text);
    const auto lines = [&](Writer& w, const TextPara& p, bool rtl) {
        using Fill = TextPara::Fill;
        const std::string& a = p.align;
        const bool right = a == "right" || (a == "start" && rtl) || (a == "end" && !rtl);
        const int how = p.fill == Fill::All ? 6 : p.fill == Fill::Center ? 5 : p.fill == Fill::Start ? (rtl ? 4 : 3) : p.fill == Fill::End ? (rtl ? 3 : 4) : a == "center" ? 2 : right ? 1 : 0;
        w.open("Properties");
        w.whole("Justification", how); w.real("FirstLineIndent", p.first); w.real("StartIndent", p.left); w.real("EndIndent", p.right); w.real("SpaceBefore", p.before); w.real("SpaceAfter", p.after);
        w.flag("AutoHyphenate", p.hyphens); w.whole("HyphenatedWordSize", 6); w.whole("PreHyphen", 2); w.whole("PostHyphen", 2); w.whole("ConsecutiveHyphens", 8); w.real("Zone", 36);
        w.reals("WordSpacing", {0.8, 1, 1.33}); w.reals("LetterSpacing", {0, 0, 0}); w.reals("GlyphSpacing", {1, 1, 1}); w.real("AutoLeading", t.leading); w.whole("LeadingType", 0); w.flag("Hanging", false); w.flag("Burasagari", false); w.whole("KinsokuOrder", 0); w.flag("EveryLineComposer", false);
        w.shut();
    };
    const auto paraAt = [&](size_t i) { TextPara p = t.paras.empty() ? t.para : t.paras[std::min(i, t.paras.size() - 1)]; if (t.paras.empty() && p.align == "start") p.align = t.align; return p; };
    std::string words = t.text;
    std::ranges::replace(words, '\n', '\r');
    for (size_t i; (i = words.find("\u2028")) != std::string::npos;) words.replace(i, 3, "\x03");
    const auto units = [&](size_t a, size_t b) { size_t n = 0; for (size_t i = a; i < b; ++i) n += i < letters.size() && letters[i] >= 0x10000 ? 2 : 1; return n; };

    Writer w;
    w.open("EngineDict");
    w.open("Editor"); w.words("Text", words + "\r"); w.shut();
    w.open("ParagraphRun");
    w.open("DefaultRunData"); w.open("ParagraphSheet"); w.whole("DefaultStyleSheet", 0); w.open("Properties"); w.shut(); w.shut(); w.open("Adjustments"); w.reals("Axis", {1, 0, 1}); w.reals("XY", {0, 0}); w.shut(); w.shut();
    std::vector<size_t> counts;
    w.list("RunArray");
    for (size_t i = 0, n = 0; i <= letters.size(); ++n) {
        size_t end = i;
        while (end < letters.size() && letters[end] != U'\n') ++end;
        w.item(); w.open("ParagraphSheet"); w.whole("DefaultStyleSheet", 0); lines(w, paraAt(n), rightToLeft(letters, i)); w.shut(); w.open("Adjustments"); w.reals("Axis", {1, 0, 1}); w.reals("XY", {0, 0}); w.shut(); w.shut();
        counts.push_back(units(i, end + 1));
        i = end + 1;
    }
    w.listEnd();
    w.counts("RunLengthArray", counts); w.whole("IsJoinable", 1);
    w.shut();
    w.open("StyleRun");
    w.open("DefaultRunData"); w.open("StyleSheet"); w.open("StyleSheetData"); w.shut(); w.shut(); w.shut();
    counts.clear();
    w.list("RunArray");
    const auto run = [&](size_t a, size_t b, const TextLook& l) { if (a >= b) return; w.item(); w.open("StyleSheet"); look(w, l); w.shut(); w.shut(); counts.push_back(units(a, b)); };
    size_t done = 0;
    for (const TextSpan& p : t.spans) { run(done, p.begin, t); run(p.begin, p.end == letters.size() ? p.end + 1 : p.end, p.look); done = p.end == letters.size() ? p.end + 1 : p.end; }
    run(done, letters.size() + 1, t);
    w.listEnd();
    w.counts("RunLengthArray", counts); w.whole("IsJoinable", 2);
    w.shut();
    w.open("GridInfo"); w.flag("GridIsOn", false); w.flag("ShowGrid", false); w.real("GridSize", 18); w.real("GridLeading", 22);
    for (const char* k : {"GridColor", "GridLeadingFillColor"}) { w.open(k); w.whole("Type", 1); w.reals("Values", {0, 0, 0, 1}); w.shut(); }
    w.flag("AlignLineHeightToGridFlags", false); w.shut();
    w.whole("AntiAlias", t.sharp ? 0 : 3); w.flag("UseFractionalGlyphWidths", true);
    const bool box = t.boxWidth > 0;
    const float tall = t.boxHeight > 0 ? t.boxHeight : t.boxWidth > 0 ? [&] { auto s = setText(t, 1, false); return s ? s->bottom : t.size; }() : 0.0f;
    w.open("Rendered"); w.whole("Version", 1); w.open("Shapes"); w.whole("WritingDirection", t.vertical ? 2 : 0);
    w.list("Children"); w.item(); w.whole("ShapeType", box); w.whole("Procession", t.vertical ? 1 : 0); w.open("Lines"); w.whole("WritingDirection", t.vertical ? 2 : 0); w.list("Children"); w.listEnd(); w.shut();
    w.open("Cookie"); w.open("Photoshop"); w.whole("ShapeType", box);
    if (box) w.reals("BoxBounds", {0, 0, t.boxWidth, tall}); else w.reals("PointBase", {0, 0});
    w.open("Base"); w.whole("ShapeType", box); w.reals("TransformPoint0", {1, 0}); w.reals("TransformPoint1", {0, 1}); w.reals("TransformPoint2", {0, 0}); w.shut();
    w.shut(); w.shut(); w.shut(); w.listEnd(); w.shut(); w.shut();
    w.shut();
    for (const char* part : {"ResourceDict", "DocumentResources"}) {
        w.open(part);
        w.list("KinsokuSet"); w.listEnd(); w.list("MojiKumiSet"); w.listEnd();
        w.whole("TheNormalStyleSheet", 0); w.whole("TheNormalParagraphSheet", 0);
        w.list("ParagraphSheetSet"); w.item(); w.words("Name", "Normal RGB"); w.whole("DefaultStyleSheet", 0); lines(w, paraAt(0), rightToLeft(letters, 0)); w.shut(); w.listEnd();
        w.list("StyleSheetSet"); w.item(); w.words("Name", "Normal RGB"); look(w, t); w.shut(); w.listEnd();
        w.list("FontSet"); for (const std::string& f : fonts) { w.item(); w.words("Name", f); w.whole("Script", 0); w.whole("FontType", 0); w.whole("Synthetic", 0); w.shut(); } w.listEnd();
        w.real("SuperscriptSize", 0.583); w.real("SuperscriptPosition", 0.333); w.real("SubscriptSize", 0.583); w.real("SubscriptPosition", 0.333); w.real("SmallCapSize", 0.7);
        w.shut();
    }

    PsdOut o;
    o.u16(1);
    const float down = box || t.vertical ? 0 : baselineOf(t);
    for (const double v : {place.a, place.b, place.c, place.d, place.e + place.c * down, place.f + place.d * down}) o.f64(v);
    o.u16(50);
    o.u32(16);
    o.open("TxLr", 6);
    o.words("Txt ", words); o.choice("textGridding", "textGridding", "None"); o.choice("Ornt", "Ornt", t.vertical ? "Vrtc" : "Hrzn"); o.choice("AntA", "Annt", t.sharp ? "Anno" : "antiAliasSmooth"); o.whole("TextIndex", 0); o.data("EngineData", w.end());
    o.u16(1);
    o.u32(16);
    o.open("warp", 5);
    const char* bend = "warpNone";
    for (const auto& [ours, theirs] : kWarpWords) if (t.warp.style == ours) bend = theirs;
    const bool bends = t.warp.style != "none";
    o.choice("warpStyle", "warpStyle", bend); o.real("warpValue", bends ? t.warp.bend * 100 : 0); o.real("warpPerspective", bends ? t.warp.across * 100 : 0); o.real("warpPerspectiveOther", bends ? t.warp.down * 100 : 0); o.choice("warpRotate", "Ornt", bends && t.warp.upright ? "Vrtc" : "Hrzn");
    for (int i = 0; i < 4; ++i) o.u32(0);
    return std::move(o.b);
}

} // namespace qd::photo
