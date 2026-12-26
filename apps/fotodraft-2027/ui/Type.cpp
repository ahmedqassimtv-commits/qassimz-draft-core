// FotoDraft 2027 - type: writing on the picture with a caret and a selection, and the panels that say how letters and
// paragraphs look, which glyphs a font has, and which looks were kept by name.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr std::array<const char*, 24> kLook{"family", "weight", "italic", "size", "leading", "pitch", "tracking", "kern", "kerning", "wide", "high", "raise", "colour", "bolder", "slanted", "underline", "struck", "caps", "script", "digits", "features", "language", "glyph", "feature"};
constexpr std::array<const char*, 10> kPara{"align", "fill", "way", "left", "right", "first", "before", "after", "kashida", "hyphens"};
constexpr std::array<std::pair<const char*, const char*>, 13> kLanguages{{{"", "Automatic"}, {"ar", "Arabic"}, {"fa", "Persian"}, {"ur", "Urdu"}, {"he", "Hebrew"}, {"en", "English"}, {"fr", "French"}, {"de", "German"}, {"es", "Spanish"}, {"it", "Italian"}, {"nl", "Dutch"}, {"ro", "Romanian"}, {"tr", "Turkish"}}};
constexpr std::array<std::pair<const char*, const char*>, 4> kDigits{{{"asis", "Digits as Typed"}, {"western", "Western Digits 123"}, {"arabic", "Arabic Digits \u0661\u0662\u0663"}, {"persian", "Persian Digits \u06F1\u06F2\u06F3"}}};
constexpr std::array<std::pair<const char*, const char*>, 16> kWarpNames{{{"none", "None"}, {"arc", "Arc"}, {"arcLower", "Arc Lower"}, {"arcUpper", "Arc Upper"}, {"arch", "Arch"}, {"bulge", "Bulge"}, {"shellLower", "Shell Lower"}, {"shellUpper", "Shell Upper"},
                                                                          {"flag", "Flag"}, {"wave", "Wave"}, {"fish", "Fish"}, {"rise", "Rise"}, {"fisheye", "Fisheye"}, {"inflate", "Inflate"}, {"squeeze", "Squeeze"}, {"twist", "Twist"}}};
// What the row of features under the letters turns on and off; "" where the name has more than one.
struct Feature { const char *tag, *icon, *name; bool own; };  // own: the font does it unless told not to
constexpr std::array<Feature, 8> kFeatures{{{"liga", "ot-liga", "Standard Ligatures", true}, {"calt", "ot-calt", "Contextual Alternates", true}, {"dlig", "ot-dlig", "Discretionary Ligatures", false}, {"swsh", "ot-swsh", "Swash", false},
                                           {"salt", "ot-salt", "Stylistic Alternates", false}, {"titl", "ot-titl", "Titling Alternates", false}, {"ordn", "ot-ordn", "Ordinals", false}, {"frac", "ot-frac", "Fractions", false}}};
struct Block { const char *id, *name; char32_t from, to; };
constexpr std::array<Block, 9> kBlocks{{{"all", "Entire Font", 0, 0x10FFFF}, {"latin", "Basic Latin", 0x21, 0x7E}, {"latin1", "Latin Supplement", 0xA1, 0x24F}, {"arabic", "Arabic", 0x600, 0x8FF}, {"forms", "Arabic Forms", 0xFB50, 0xFEFC},
                                        {"marks", "Punctuation", 0x2010, 0x206F}, {"money", "Currency", 0x20A0, 0x20CF}, {"maths", "Arrows and Mathematics", 0x2190, 0x22FF}, {"none", "Without a Letter", 0, 0}}};

template <std::size_t N>
bool one(const std::array<const char*, N>& list, std::string_view k) { return std::ranges::any_of(list, [&](const char* s) { return k == s; }); }
std::vector<char32_t> letters(std::string_view s) {
    std::vector<char32_t> out;
    for (std::size_t i = 0; i < s.size();) {
        const auto b = static_cast<std::uint8_t>(s[i++]);
        const int more = b < 0x80 ? 0 : b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
        char32_t c = more == 0 ? b : more == 1 ? b & 0x1Fu : more == 2 ? b & 0x0Fu : b & 0x07u;
        for (int k = 0; k < more && i < s.size(); ++k) c = c << 6 | (static_cast<std::uint8_t>(s[i++]) & 0x3Fu);
        out.push_back(c);
    }
    return out;
}
std::string utf8(char32_t c) {
    std::string s;
    if (c < 0x80) s += static_cast<char>(c);
    else if (c < 0x800) { s += static_cast<char>(0xC0 | (c >> 6)); s += static_cast<char>(0x80 | (c & 63)); }
    else if (c < 0x10000) { s += static_cast<char>(0xE0 | (c >> 12)); s += static_cast<char>(0x80 | (c >> 6 & 63)); s += static_cast<char>(0x80 | (c & 63)); }
    else { s += static_cast<char>(0xF0 | (c >> 18)); s += static_cast<char>(0x80 | (c >> 12 & 63)); s += static_cast<char>(0x80 | (c >> 6 & 63)); s += static_cast<char>(0x80 | (c & 63)); }
    return s;
}
bool isMark(char32_t c) { return (c >= 0x064B && c <= 0x065F) || c == 0x0670 || (c >= 0x0300 && c <= 0x036F) || (c >= 0x0610 && c <= 0x061A) || (c >= 0x06D6 && c <= 0x06ED && c != 0x06DD && c != 0x06DE) || c == 0x200C || c == 0x200D; }
int sort(char32_t c) {  // letters, spaces and signs each make words of their own
    if (c == U'\n' || c == 0x2028) return 3;
    if (c == U' ' || c == U'\t' || c == 0xA0 || c == 0x3000) return 0;
    if (c < 0x30 || (c > 0x39 && c < 0x41) || (c > 0x5A && c < 0x61 && c != U'_') || (c > 0x7A && c < 0xA0) || c == 0x060C || c == 0x061B || c == 0x061F || (c >= 0x2010 && c <= 0x206F)) return 2;
    return 1;
}
double at(const Json& list, std::size_t i) { const auto& a = list.asArray(); return i < a.size() ? a[i].asNumber() : 0; }
std::filesystem::path beside(const std::string& settings, const char* name) { return std::filesystem::path(std::u8string(settings.begin(), settings.end())).parent_path() / name; }
Json only(const Json& from, const auto& keys) { Json j = Json::object(); for (const char* k : keys) if (from.contains(k)) j[k] = from.at(k); return j; }
}  // namespace

// ---------------------------------------------------------------- how letters look now
Json Editor::startType() {
    return *Json::parse(R"({"family":"Vazirmatn","weight":400,"italic":false,"size":72,"leading":1.2,"pitch":0,"tracking":0,"kern":0,"kerning":"metrics","wide":1,"high":1,"raise":0,"bolder":false,"slanted":false,"underline":false,
        "struck":false,"caps":"asis","script":"normal","digits":"asis","features":"","language":"","align":"start","fill":"no","way":"auto","left":0,"right":0,"first":0,"before":0,"after":0,"kashida":0,"hyphens":true,"sharp":false,"vertical":false})");
}
const Json* Editor::typeLayer() const {
    const Json* l = m_typing ? (m_typing->made ? layerById(m_typing->id) : nullptr) : activeLayer();
    return l && l->at("kind").asString() == "text" ? l : nullptr;
}
// The look of the letters that a change would reach: the first of the chosen ones, or the one before the caret.
Json Editor::typeNow() const {
    const Json* l = typeLayer();
    Json j = l ? l->at("text") : m_type;
    if (!l) j["colour"] = Json(m_front);
    std::size_t from = 0;
    if (l && m_typing) {
        const auto [a, b] = chosen();
        from = a < b || a == 0 ? a : a - 1;
    }
    if (j.contains("spans")) {
        for (const Json& p : j.at("spans").asArray())
            if (from >= static_cast<std::size_t>(p.at("from").asNumber()) && from < static_cast<std::size_t>(p.at("to").asNumber())) { const Json look = p.at("look"); for (const auto& [k, v] : look.asObject()) j[k] = v; break; }
    }
    if (j.contains("paras")) {
        std::size_t line = 0;
        if (m_typing) { const auto all = letters(j.at("text").asString()); line = static_cast<std::size_t>(std::count(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min(chosen().first, all.size())), U'\n')); }
        const auto& paras = j.at("paras").asArray();
        const Json p = paras[std::min(line, paras.size() - 1)];
        for (const auto& [k, v] : p.asObject()) j[k] = v;
    }
    if (m_typing) for (const auto& [k, v] : m_typing->next.asObject()) j[k] = v;
    return j;
}
void Editor::typeSet(Json change, bool live) {
    bool letters_ = false, lines = false;
    for (const auto& [k, v] : change.asObject()) {
        letters_ = letters_ || one(kLook, k);
        lines = lines || one(kPara, k);
        if (m_type.contains(k)) m_type[k] = v;  // and so does what is written next
        if (k == "colour") setColour(v.asString());
    }
    if (change.contains("align")) m_type["fill"] = Json("no");
    const Json* l = typeLayer();
    if (!l) { redraw(); return; }
    change["id"] = l->at("id");
    if (m_typing) {
        live = true;  // one step with the writing itself
        auto [from, to] = chosen();
        if (letters_ && from == to) {
            if (change.contains("kern") && from > 0) --from;
            else {  // for what is typed at the caret
                change.asObject().erase("id");
                for (const auto& [k, v] : change.asObject()) if (one(kLook, k)) m_typing->next[k] = v;
                if (!lines) { redraw(); return; }
                change = only(change, kPara);
                change["id"] = l->at("id");
            }
        }
        if (letters_ || lines) { change["from"] = Json(static_cast<double>(from)); change["to"] = Json(static_cast<double>(to)); }
        keepWriting();
    }
    if (live) change["live"] = Json(true);
    run("text.set", change);
}

// ---------------------------------------------------------------- writing
std::pair<std::size_t, std::size_t> Editor::chosen() const { return m_typing ? std::minmax({m_typing->caret, m_typing->anchor}) : std::pair<std::size_t, std::size_t>{0, 0}; }
void Editor::keepWriting() {  // so that Ctrl+Z takes back what was typed, one press at a time
    const Json* l = typeLayer();
    if (!m_typing || !l) return;
    Json all = l->at("text");
    if (!all.contains("spans")) all["spans"] = Json::array();
    if (!all.contains("paras")) all["paras"] = Json::array();
    if (!all.contains("glyph")) all["glyph"] = Json(0);
    if (m_typing->before.size() > 200) m_typing->before.erase(m_typing->before.begin());
    m_typing->before.push_back({std::move(all), m_typing->caret, m_typing->anchor});
}
void Editor::typeIn(const std::string& s, std::size_t from, std::size_t to) {
    if (!m_typing || !photo()) return;
    Typing& k = *m_typing;
    if (!k.made) {
        if (s.empty()) return;
        Json a = m_type;
        a["colour"] = Json(m_front);
        for (const auto& [q, v] : k.next.asObject()) a[q] = v;
        a["text"] = Json(s);
        a["x"] = Json(k.x);
        a["y"] = Json(k.y);
        a["boxWidth"] = Json(k.width);
        a["boxHeight"] = Json(k.height);
        a["baseline"] = Json(k.width <= 0);  // a click is where the letters stand
        a["live"] = Json(true);
        if (!run("text.new", a)) { m_typing.reset(); return; }
        k.id = static_cast<std::uint32_t>(m_info.at("active").asNumber());
        k.made = true;
    } else {
        keepWriting();
        Json a = k.next;
        a["id"] = Json(static_cast<double>(k.id));
        a["from"] = Json(static_cast<double>(from));
        a["to"] = Json(static_cast<double>(to));
        a["insert"] = Json(s);
        a["live"] = Json(true);
        if (!run("text.type", a)) return;
    }
    if (const Json* l = layerById(k.id)) k.text = l->at("text").at("text").asString();
    k.next = Json::object();
    k.caret = k.anchor = from + letters(s).size();
    k.along.reset();
    k.moved = m_ticks;
}
void Editor::typeBegin(std::uint32_t id, std::size_t caret, std::size_t anchor) {
    const Json* l = layerById(id);
    if (!l || l->at("kind").asString() != "text") return;
    if (l->at("locked").asBool()) { say("\"" + l->at("name").asString() + "\" is locked"); return; }
    Typing t;
    t.id = id;
    t.made = true;
    run("layer.select", object({{"id", Json(static_cast<double>(id))}}));
    t.text = layerById(id)->at("text").at("text").asString();
    t.was = t.text;
    const std::size_t n = letters(t.text).size();
    t.caret = std::min(caret, n);
    t.anchor = std::min(anchor, n);
    m_typing = std::move(t);
    redraw();
}
// Where its letters lie, asked for once for every state of the picture.
const Json& Editor::typePlaces() {
    const Json* l = typeLayer();
    static const Json none;
    if (!l || !photo()) return none;
    const std::pair key{m_serial, static_cast<std::uint32_t>(l->at("id").asNumber())};
    if (m_placesOf != key) {
        m_placesOf = key;
        auto j = Json::parse(qd_photo_text_json(photo(), key.second));
        m_places = j ? std::move(*j) : Json();
    }
    return m_places;
}
std::size_t Editor::lineOf(std::size_t caret) {
    const auto& lines = typePlaces().at("lines").asArray();
    std::size_t found = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) if (caret >= static_cast<std::size_t>(lines[i].at("begin").asNumber())) found = i;
    return found;
}
std::array<double, 4> Editor::caretAt(std::size_t caret) {
    const auto& lines = typePlaces().at("lines").asArray();
    if (lines.empty()) return {};
    const Json& l = lines[lineOf(caret)];
    const auto& c = l.at("carets").asArray();
    const std::size_t i = std::min(caret - static_cast<std::size_t>(l.at("begin").asNumber()), c.size() / 4 - 1) * 4;
    return {c[i].asNumber(), c[i + 1].asNumber(), c[i + 2].asNumber(), c[i + 3].asNumber()};
}
// The caret of a line that is nearest to a point of the picture.
std::size_t Editor::nearestIn(std::size_t line, double x, double y) {
    const Json& l = typePlaces().at("lines").asArray()[line];
    const auto& c = l.at("carets").asArray();
    std::size_t best = 0;
    double least = 1e30;
    for (std::size_t i = 0; i + 3 < c.size(); i += 4) {  // how far from the caret's own line, not from its middle
        const double ax = c[i].asNumber(), ay = c[i + 1].asNumber(), bx = c[i + 2].asNumber() - ax, by = c[i + 3].asNumber() - ay, t = std::clamp(((x - ax) * bx + (y - ay) * by) / std::max(1e-9, bx * bx + by * by), 0.0, 1.0);
        if (const double d = std::hypot(x - ax - t * bx, y - ay - t * by); d < least - 1e-6) { least = d; best = i / 4; }
    }
    const auto begin = static_cast<std::size_t>(l.at("begin").asNumber());
    // The end of a line that goes on is the beginning of the next one: stay on this one.
    const auto& lines = typePlaces().at("lines").asArray();
    if (best > 0 && line + 1 < lines.size() && begin + best == static_cast<std::size_t>(lines[line + 1].at("begin").asNumber())) --best;
    return begin + best;
}
std::size_t Editor::typeAt(double x, double y) {
    const auto& lines = typePlaces().at("lines").asArray();
    if (lines.empty()) return 0;
    std::size_t best = 0;
    double least = 1e30;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto& c = lines[i].at("carets").asArray();
        double d = 1e30;
        for (std::size_t k = 0; k + 3 < c.size(); k += 4) {  // up and down first, then along
            const double ax = c[k].asNumber(), ay = c[k + 1].asNumber(), bx = c[k + 2].asNumber() - ax, by = c[k + 3].asNumber() - ay, len = std::max(1e-6, std::hypot(bx, by));
            const double t = ((x - ax) * bx + (y - ay) * by) / len, over = t < 0 ? -t : t > len ? t - len : 0, side = std::fabs((x - ax) * by - (y - ay) * bx) / len;
            d = std::min(d, over * 1000 + side);
        }
        if (d < least) { least = d; best = i; }
    }
    return nearestIn(best, x, y);
}
void Editor::caretTo(std::size_t to, bool choose) {
    if (!m_typing) return;
    m_typing->caret = to;
    if (!choose) m_typing->anchor = to;
    m_typing->next = Json::object();
    m_typing->moved = m_ticks;
    redraw();
}
std::pair<std::size_t, std::size_t> Editor::wordAt(std::size_t i) const {
    const auto all = letters(m_typing->text);
    if (all.empty()) return {0, 0};
    i = std::min(i, all.size() - 1);
    const auto same = [&](std::size_t a) { return isMark(all[a]) || sort(all[a]) == sort(all[i]); };
    std::size_t a = i, b = i + 1;
    while (a > 0 && same(a - 1)) --a;
    while (b < all.size() && same(b)) ++b;
    return {a, b};
}

bool Editor::typeKey(int vk, unsigned mods) {
    enum { kBackKey = 8, kEnterKey = 13, kEscKey = 27, kPageUp = 33, kPageDown = 34, kEndKey = 35, kHomeKey = 36, kLeftKey = 37, kUpKey = 38, kRightKey = 39, kDownKey = 40, kDeleteKey = 46 };
    Typing& t = *m_typing;
    const bool ctrl = mods & ModCtrl, shift = mods & ModShift, alt = mods & ModAlt;
    const auto all = letters(t.text);
    const auto [from, to] = chosen();
    if (vk == kEscKey || (vk == kEnterKey && ctrl)) { finishTool(vk != kEscKey); return true; }
    const Json now = typeNow();
    const auto by = [&](const char* key, double step, double lo, double hi) { typeSet(object({{key, Json(std::clamp(now.at(key).asNumber() + step, lo, hi))}}), true); return true; };
    if (alt && (vk == kLeftKey || vk == kRightKey)) {  // the letters nearer and farther: one gap at a caret, all the chosen ones
        const double step = (vk == kRightKey ? 20 : -20) * (ctrl ? 5 : 1);
        return by(from == to ? "kern" : "tracking", step, -1000, 10000);
    }
    if (alt && (vk == kUpKey || vk == kDownKey)) {
        const double step = (vk == kUpKey ? 1 : -1) * (ctrl ? 10 : 2);
        if (shift) return by("raise", step, -5000, 5000);
        const double pitch = now.at("pitch").asNumber() > 0 ? now.at("pitch").asNumber() : now.at("size").asNumber() * now.at("leading").asNumber();
        typeSet(object({{"pitch", Json(std::max(0.1, pitch - step))}}), true);
        return true;
    }
    if (ctrl && shift && (vk == 0xBE || vk == 0xBC)) return by("size", (vk == 0xBE ? 1 : -1) * (alt ? 10 : 2), 1, 5000);
    if (ctrl && shift) {
        const auto flip = [&](const char* key) { typeSet(object({{key, Json(!now.at(key).asBool())}}), true); return true; };
        const auto swap_ = [&](const char* key, const char* on, const char* off) { typeSet(object({{key, Json(now.at(key).asString() == on ? off : on)}}), true); return true; };
        switch (vk) {
        case 'B': return flip("bolder");
        case 'I': return flip("slanted");
        case 'U': return flip("underline");
        case 0xBF: return flip("struck");
        case 'K': return swap_("caps", "all", "asis");
        case 'H': return swap_("caps", "small", "asis");
        case 0xBB: return swap_("script", "super", "normal");
        case 'L': typeSet(object({{"align", Json("left")}}), true); return true;
        case 'C': typeSet(object({{"align", Json("center")}}), true); return true;
        case 'R': typeSet(object({{"align", Json("right")}}), true); return true;
        case 'J': typeSet(object({{"fill", Json("start")}}), true); return true;
        case 'F': typeSet(object({{"fill", Json("all")}}), true); return true;
        default: break;
        }
    }
    if (vk == kEnterKey) { typeIn(shift ? "\u2028" : "\n", from, to); return true; }  // with Shift the line ends, the paragraph goes on
    if (vk == kBackKey || vk == kDeleteKey) {
        if (!t.made) return true;
        if (from != to) typeIn("", from, to);
        else if (vk == kBackKey && from > 0) typeIn("", ctrl ? wordAt(from - 1).first : from - 1, from);
        else if (vk == kDeleteKey && to < all.size()) {
            std::size_t end = ctrl ? wordAt(to).second : to + 1;
            while (end < all.size() && isMark(all[end])) ++end;
            typeIn("", from, end);
        }
        return true;
    }
    if (ctrl && !shift && !alt) {
        if (vk == 'A') { t.anchor = 0; t.caret = all.size(); t.next = Json::object(); redraw(); return true; }
        if ((vk == 'C' || vk == 'X') && from != to) {
            std::string s;
            for (std::size_t i = from; i < to; ++i) s += utf8(all[i]);
            m_host.setWords(s);
            if (vk == 'X') typeIn("", from, to);
            return true;
        }
        if (vk == 'C' || vk == 'X') return true;
        if (vk == 'V') {
            std::string s = m_host.words();
            std::erase(s, '\r');
            if (!s.empty()) typeIn(s, from, to);
            return true;
        }
        if (vk == 'Z') {
            if (t.before.empty()) return true;
            Typed was = std::move(t.before.back());
            t.before.pop_back();
            was.text["id"] = Json(static_cast<double>(t.id));
            was.text["live"] = Json(true);
            if (run("text.set", was.text)) { t.text = was.text.at("text").asString(); t.caret = was.caret; t.anchor = was.anchor; t.next = Json::object(); }
            return true;
        }
    }
    if (vk < kPageUp || vk > kDownKey) return !ctrl;  // letters arrive as characters; what is held with Ctrl may be a menu's
    const auto& lines = typePlaces().at("lines").asArray();
    if (lines.empty()) return true;
    const std::size_t line = lineOf(t.caret);
    const Json& l = lines[line];
    const bool stands = typePlaces().at("vertical").asBool();
    int ahead = 0, down = 0;  // in letters, in lines
    if (vk == kLeftKey || vk == kRightKey) (stands ? down : ahead) = (vk == kRightKey) != (stands || l.at("rtl").asBool()) ? 1 : -1;
    if (vk == kUpKey || vk == kDownKey) (stands ? ahead : down) = vk == kDownKey ? 1 : -1;
    if (vk == kPageUp || vk == kPageDown) down = (vk == kPageDown ? 1 : -1) * 10;
    if (vk == kHomeKey) { t.along.reset(); caretTo(ctrl ? 0 : static_cast<std::size_t>(l.at("begin").asNumber()), shift); }
    else if (vk == kEndKey) {
        const auto end = static_cast<std::size_t>(l.at("end").asNumber());
        const bool goes = line + 1 < lines.size() && static_cast<std::size_t>(lines[line + 1].at("begin").asNumber()) == end;
        t.along.reset();
        caretTo(ctrl ? all.size() : goes && end > 0 ? end - 1 : end, shift);
    } else if (ahead) {
        std::size_t to_ = t.caret;
        if (from != to && !shift && !ctrl) to_ = ahead > 0 ? to : from;  // out of what was chosen, by the side of the arrow
        else if (ctrl) {
            if (ahead > 0) { while (to_ < all.size() && sort(all[to_]) != 1) ++to_; while (to_ < all.size() && (sort(all[to_]) == 1 || isMark(all[to_]))) ++to_; }
            else { while (to_ > 0 && sort(all[to_ - 1]) != 1) --to_; while (to_ > 0 && (sort(all[to_ - 1]) == 1 || isMark(all[to_ - 1]))) --to_; }
        } else if (ahead > 0) { if (to_ < all.size()) ++to_; while (to_ < all.size() && isMark(all[to_])) ++to_; }
        else { if (to_ > 0) --to_; while (to_ > 0 && isMark(all[to_])) --to_; }
        t.along.reset();
        caretTo(to_, shift);
    } else if (down) {
        const auto c = caretAt(t.caret);
        if (!t.along) t.along = {{(c[0] + c[2]) / 2, (c[1] + c[3]) / 2}};
        const auto goal = *t.along;
        const auto next = static_cast<std::ptrdiff_t>(line) + down;
        if (next < 0) caretTo(0, shift);
        else if (next >= static_cast<std::ptrdiff_t>(lines.size())) caretTo(all.size(), shift);
        else {  // the same way along the line, a line further
            const auto& a = l.at("base").asArray();
            const auto& b = lines[static_cast<std::size_t>(next)].at("carets").asArray();
            const double dx = a[2].asNumber() - a[0].asNumber(), dy = a[3].asNumber() - a[1].asNumber(), len = std::max(1e-6, std::hypot(dx, dy)), ux = len > 1e-5 ? dx / len : stands ? 0 : 1, uy = len > 1e-5 ? dy / len : stands ? 1 : 0;
            const double px = (b[0].asNumber() + b[2].asNumber()) / 2, py = (b[1].asNumber() + b[3].asNumber()) / 2, s = (goal[0] - px) * ux + (goal[1] - py) * uy;
            caretTo(nearestIn(static_cast<std::size_t>(next), px + s * ux, py + s * uy), shift);
        }
        t.along = goal;
    }
    return true;
}

// ---------------------------------------------------------------- the pointer on it
std::array<std::array<double, 2>, 4> Editor::typeFrame() {
    std::array<std::array<double, 2>, 4> q{};
    const Json& f = typePlaces().at("frame");
    if (f.isArray()) for (std::size_t i = 0; i < 4; ++i) q[i] = {at(f, i * 2), at(f, i * 2 + 1)};
    return q;
}
// 0..7 round the box from the top left, 8 inside, 9 beside it, -1 away.
int Editor::typePart(float sx, float sy) {
    const Json* l = typeLayer();
    if (!l) return -1;
    const auto q = typeFrame();
    std::array<std::array<float, 2>, 4> p{};
    for (std::size_t i = 0; i < 4; ++i) p[i] = toScreen(q[i][0], q[i][1]);
    if (l->at("text").at("boxWidth").asNumber() > 0)
        for (int i = 0; i < 8; ++i) {
            const auto &a = p[static_cast<std::size_t>(i / 2)], &b = p[static_cast<std::size_t>(i / 2 + 1) % 4];
            const float x = i % 2 ? (a[0] + b[0]) / 2 : a[0], y = i % 2 ? (a[1] + b[1]) / 2 : a[1];
            if (std::hypot(sx - x, sy - y) < 8) return i;
        }
    float out = -1e9f;  // how far outside of the nearest side
    const bool turns = (p[1][0] - p[0][0]) * (p[3][1] - p[0][1]) - (p[1][1] - p[0][1]) * (p[3][0] - p[0][0]) > 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto &a = p[i], &b = p[(i + 1) % 4];
        const float dx = b[0] - a[0], dy = b[1] - a[1], len = std::max(1e-3f, std::hypot(dx, dy));
        out = std::max(out, ((sx - a[0]) * dy - (sy - a[1]) * dx) / len * (turns ? 1.0f : -1.0f));
    }
    return out <= 6 ? 8 : out <= 70 ? 9 : -1;
}
// A press while something is being written. true: it was for the writing.
bool Editor::typeDown(const Mouse& m, double x, double y) {
    Typing& t = *m_typing;
    if (!t.made || m.button) return false;
    int part = typePart(m.x, m.y);
    if (part == 8 && (m.mods & ModCtrl)) part = 9;
    if (part < 0) return false;
    m_drag.on = true;
    m_drag.tool = "typing";
    m_drag.handle = part;
    m_drag.x0 = x;
    m_drag.y0 = y;
    m_drag.rect = {typeLayer()->at("text").at("boxWidth").asNumber(), typeLayer()->at("text").at("boxHeight").asNumber(), 0, 0};
    if (part != 8) return true;
    const std::size_t i = typeAt(x, y);
    t.along.reset();
    const int again = m_ticks - t.pressed < 30 && t.pressedAt == i ? t.presses % 4 + 1 : m.twice ? 2 : 1;  // a word, a line, all of it
    t.pressed = m_ticks;
    t.pressedAt = i;
    t.presses = again;
    if (again == 2) { const auto [a, b] = wordAt(i); t.anchor = a; caretTo(b, true); }
    else if (again == 3) { const Json& l = typePlaces().at("lines").asArray()[lineOf(i)]; t.anchor = static_cast<std::size_t>(l.at("begin").asNumber()); caretTo(static_cast<std::size_t>(l.at("end").asNumber()), true); }
    else if (again == 4) { t.anchor = 0; caretTo(letters(t.text).size(), true); }
    else caretTo(i, (m.mods & ModShift) != 0);
    return true;
}
void Editor::typeDrag(const Mouse& m, double x, double y) {
    if (!m_typing) return;
    Typing& t = *m_typing;
    const int part = m_drag.handle;
    if (part == 8) { if (t.presses < 2) caretTo(typeAt(x, y), true); return; }
    if (part == 9) {
        const double dx = std::round(x - m_drag.x0), dy = std::round(y - m_drag.y0);
        if (dx != 0 || dy != 0) run("layer.nudge", object({{"dx", Json(dx)}, {"dy", Json(dy)}, {"live", Json(true)}}));
        m_drag.x0 += dx;
        m_drag.y0 += dy;
        return;
    }
    // A side of the box: the lines break anew inside it, the letters keep their size.
    const auto q = typeFrame();
    const double ax = q[1][0] - q[0][0], ay = q[1][1] - q[0][1], bx = q[3][0] - q[0][0], by = q[3][1] - q[0][1], a = std::max(1e-6, std::hypot(ax, ay)), b = std::max(1e-6, std::hypot(bx, by));
    const Json& now = typeLayer()->at("text");
    const double w = now.at("boxWidth").asNumber(), h0 = now.at("boxHeight").asNumber(), k = w / a, h = h0 > 0 ? h0 : b * k;
    const double px = x - q[0][0], py = y - q[0][1], u = (px * ax + py * ay) / a * k, v = (px * bx + py * by) / b * k;  // in the text's own pixels
    const bool left = part == 0 || part == 6 || part == 7, right = part >= 2 && part <= 4, top = part <= 2, bottom = part >= 4 && part <= 6;
    const double nw = std::max(4.0, left ? w - u : right ? u : w), nh = std::max(4.0, top ? h - v : bottom ? v : h);
    Json j = object({{"id", Json(static_cast<double>(t.id))}, {"boxWidth", Json(nw)}, {"live", Json(true)}});
    if (top || bottom) j["boxHeight"] = Json(nh);
    const double du = left ? w - nw : 0, dv = top ? h - nh : 0;
    const double mx = std::round((ax / a * du + bx / b * dv) / k), my = std::round((ay / a * du + by / b * dv) / k);
    run("text.set", j);
    if (mx != 0 || my != 0) run("layer.nudge", object({{"dx", Json(mx)}, {"dy", Json(my)}, {"live", Json(true)}}));
}

void Editor::drawTyping() {
    const Typing& t = *m_typing;
    const Color line = m_painter.tone(C::accent), soft = m_painter.tone(C::accentRange);  // the picture's part is drawn in plain colours
    const auto screen = [&](double x, double y) { const auto p = toScreen(x, y); return Canvas::Point{p[0], p[1]}; };
    const bool caret = (m_ticks - t.moved) / 32 % 2 == 0;
    const auto both = [&](Canvas::Point a, Canvas::Point b) { m_c->polyline({a, b}, 3, C::white); m_c->polyline({a, b}, 1.4f, C::black); };
    if (!t.made) {
        if (t.width > 0) {
            const auto a = screen(t.x, t.y), z = screen(t.x + t.width, t.y + t.height);
            m_c->strokeRect({a.x, a.y, z.x - a.x, z.y - a.y}, 1, line);
        }
        if (!caret) return;
        const double size = m_type.at("size").asNumber(), top = t.width > 0 ? t.y : t.y - size * 0.9;
        const bool rtl = m_type.at("way").asString() == "rtl" && t.width > 0;
        both(screen(t.x + (rtl ? t.width : 0), top), screen(t.x + (rtl ? t.width : 0), top + size * 1.15));
        return;
    }
    const Json* l = typeLayer();
    const Json& places = typePlaces();
    if (!l || !places.isObject()) return;
    const auto [from, to] = chosen();
    const auto& lines = places.at("lines").asArray();
    const bool boxed = l->at("text").at("boxWidth").asNumber() > 0, bends = l->at("text").contains("warp");
    for (const Json& k : lines) {
        const auto begin = static_cast<std::size_t>(k.at("begin").asNumber()), end = static_cast<std::size_t>(k.at("end").asNumber());
        const auto& c = k.at("cells").asArray();
        const auto near_ = [](Canvas::Point a, Canvas::Point b) { return std::hypot(a.x - b.x, a.y - b.y) < 0.6f; };
        std::array<Canvas::Point, 4> run_{};  // letters beside one another are one piece, with no seams
        bool any = false;
        const auto put = [&] { if (any) m_c->fillPolygon({run_[0], run_[1], run_[2], run_[3]}, soft); any = false; };
        for (std::size_t i = std::max(from, begin); i < std::min(to, end); ++i) {
            const std::size_t o = (i - begin) * 8;
            if (o + 7 >= c.size()) break;
            std::array<Canvas::Point, 4> q;
            for (std::size_t p = 0; p < 4; ++p) q[p] = screen(c[o + p * 2].asNumber(), c[o + p * 2 + 1].asNumber());
            if (any && !bends && near_(q[0], run_[1])) { run_[1] = q[1]; run_[2] = q[2]; }
            else if (any && !bends && near_(q[1], run_[0])) { run_[0] = q[0]; run_[3] = q[3]; }
            else { put(); run_ = q; any = true; }
        }
        put();
        if (!boxed) { const auto& b = k.at("base").asArray(); m_c->polyline({screen(b[0].asNumber(), b[1].asNumber()), screen(b[2].asNumber(), b[3].asNumber())}, 1, line); }
    }
    if (from == to && caret) { const auto c = caretAt(t.caret); both(screen(c[0], c[1]), screen(c[2], c[3])); }
    if (!boxed) return;
    const auto q = typeFrame();
    std::array<Canvas::Point, 4> p;
    for (std::size_t i = 0; i < 4; ++i) p[i] = screen(q[i][0], q[i][1]);
    m_c->polyline({p[0], p[1], p[2], p[3], p[0]}, 1, line);
    for (std::size_t i = 0; i < 8; ++i) {
        const auto &a = p[i / 2], &b = p[(i / 2 + 1) % 4];
        const float x = i % 2 ? (a.x + b.x) / 2 : a.x, y = i % 2 ? (a.y + b.y) / 2 : a.y;
        m_c->fillRect({x - 4, y - 4, 8, 8}, line);
        m_c->fillRect({x - 3, y - 3, 6, 6}, C::white);
        if (i == 4 && places.at("more").asBool()) { m_c->polyline({{x - 2.5f, y}, {x + 2.5f, y}}, 1.2f, line); m_c->polyline({{x, y - 2.5f}, {x, y + 2.5f}}, 1.2f, line); }  // there is more than it shows
    }
}

// ---------------------------------------------------------------- Character
const Json& Editor::stylesOf(const std::string& family) {
    const auto it = m_fontStyles.find(family);
    if (it != m_fontStyles.end()) return it->second;
    auto j = Json::parse(qd_photo_font_styles_json(family.c_str()));
    return m_fontStyles[family] = j ? std::move(*j) : Json::array();
}
void Editor::typeFamily(const std::string& id, const Rect& r) {
    const std::string family = typeNow().at("family").asString();
    dropdown(id + "family", family, r, [this, r] { fontMenu(r.x, r.bottom() + 4, [this](const std::string& f) { typeSet(object({{"family", Json(f)}}), false); }); });
}
void Editor::typeStyle(const std::string& id, const Rect& r) {
    const Json now = typeNow();
    const int weight = static_cast<int>(now.at("weight").asNumber());
    const bool leans = now.at("italic").asBool();
    const Json& styles = stylesOf(now.at("family").asString());
    std::string name;
    double least = 1e9;  // the one that stands for what is asked
    for (const Json& s : styles.asArray()) if (const double d = std::fabs(at(s, 1) - weight) + ((at(s, 2) != 0) != leans ? 1000 : 0); d < least) { least = d; name = s.asArray()[0].asString(); }
    dropdown(id + "style", name.empty() ? "Regular" : name, r, [this, r, name, family = now.at("family").asString()] {
        std::vector<Row> rows;
        for (const Json& s : stylesOf(family).asArray()) { Row k; k.label = s.asArray()[0].asString(); k.ui = "style"; k.args = object({{"weight", Json(at(s, 1))}, {"italic", Json(at(s, 2) != 0)}}); k.check = k.label == name ? "on" : ""; rows.push_back(std::move(k)); }
        openMenu(std::move(rows), r.x, r.bottom() + 4, [this](const Row& k) { typeSet(k.args, false); });
    });
}
// A sign that is dragged from side to side, and the number beside it.
void Editor::dial(const std::string& id, std::string_view sign, const std::string& tip, const Rect& r, double value, double lo, double hi, double step, std::string_view unit, std::function<void(double, bool)> set, int digits) {
    icon(sign, {r.x + 1, r.y + (r.h - 18) / 2, 18, 18}, ink(id + "~", C::textStrong, C::textMuted));
    number(id, "", {r.x + 26, r.y, r.w - 26, r.h}, value, lo, hi, step, unit, set, digits);
    Hit& k = hit({r.x, r.y, 24, r.h}, id + "~", Cursor::SizeWE);
    k.tip = tip;
    k.down = [this](const Mouse&) { m_drag.x0 = m_mouse.x; m_drag.viewX = 0; };
    const auto to = [=, this] { return std::clamp(value + std::round(m_drag.viewX / 2) * step, lo, hi); };
    k.drag = [=, this](const Mouse& m) { m_drag.viewX = m.x - m_drag.x0; set(to(), true); };
    k.up = [=, this](const Mouse&) { if (m_drag.viewX != 0) set(to(), false); };
}
float Editor::typeLetters(const std::string& id, float x, float y, float w) {
    const Json now = typeNow();
    const float half = (w - 10) / 2, h = 26;
    const auto left = [&] { return Rect{x, y, half, h}; };
    const auto right = [&] { return Rect{x + half + 10, y, half, h}; };
    const auto plain = [this](const char* key, double by = 1) { return [this, key, by](double v, bool live) { typeSet(object({{key, Json(v / by)}}), live); }; };
    typeFamily(id, {x, y, w, h});
    y += 32;
    typeStyle(id, {x, y, w, h});
    y += 34;
    const double size = now.at("size").asNumber(), pitch = now.at("pitch").asNumber();
    dial(id + "size", "type-size", "Font size", left(), size, 1, 5000, 1, "px", plain("size"), 1);
    dial(id + "leading", "leading", "From one baseline to the next; 0 is automatic", right(), pitch > 0 ? pitch : size * now.at("leading").asNumber(), 0, 5000, 1, pitch > 0 ? "px" : "auto", plain("pitch"), 1);
    y += 32;
    {   // between two letters: as the font says, by their shapes, or by hand
        const Rect r = left();
        const std::string how = now.at("kerning").asString();
        const double kern = now.at("kern").asNumber();
        icon("kern", {r.x + 1, r.y + 4, 18, 18}, C::textMuted);
        hit({r.x, r.y, 24, r.h}, id + "kern~").tip = "Between two letters";
        const Rect b{r.x + 26, r.y, r.w - 26, r.h};
        dropdown(id + "kerning", kern != 0 ? std::to_string(static_cast<int>(kern)) : how == "optical" ? "Optical" : how == "none" ? "0" : "Metrics", b, [this, b, how, kern] {
            std::vector<Row> rows;
            for (const auto& [k, name] : std::initializer_list<std::pair<const char*, const char*>>{{"metrics", "Metrics"}, {"optical", "Optical"}, {"none", "0"}}) { Row q; q.label = name; q.args = object({{"kerning", Json(k)}, {"kern", Json(0)}}); q.check = kern == 0 && how == k ? "on" : ""; rows.push_back(std::move(q)); }
            Row line;
            line.separator = true;
            rows.push_back(line);
            for (const int v : {-100, -75, -50, -25, -10, -5, 5, 10, 25, 50, 75, 100, 200}) { Row q; q.label = std::to_string(v); q.args = object({{"kern", Json(v)}}); q.check = static_cast<int>(kern) == v ? "on" : ""; rows.push_back(std::move(q)); }
            openMenu(std::move(rows), b.x, b.bottom() + 4, [this](const Row& q) { typeSet(q.args, false); });
        });
    }
    dial(id + "tracking", "track", "Between all the letters", right(), now.at("tracking").asNumber(), -1000, 10000, 10, "", plain("tracking"));
    y += 32;
    dial(id + "high", "scale-high", "Vertical scale", left(), now.at("high").asNumber() * 100, 1, 1000, 1, "%", plain("high", 100));
    dial(id + "wide", "scale-wide", "Horizontal scale", right(), now.at("wide").asNumber() * 100, 1, 1000, 1, "%", plain("wide", 100));
    y += 32;
    dial(id + "raise", "baseline", "How far above the baseline", left(), now.at("raise").asNumber(), -5000, 5000, 1, "px", plain("raise"), 1);
    {
        const Rect r = right();
        text("Color", {r.x + 2, r.y, 44, r.h}, 12, C::textMuted);
        const Rect sw{r.x + 48, r.y + 3, r.w - 48, 20};
        swatch(sw, now.at("colour").asString(), 4);
        Hit& s = hit(sw, id + "colour");
        s.tip = "Give the letters a colour";
        s.down = [this, c = now.at("colour").asString()](const Mouse&) { typeColour(c); };
    }
    y += 36;
    const float step = w / 8, wide = std::min(30.0f, step - 1);
    const auto key = [&](int i, const char* name, const char* sign, const char* tip, bool on, Json change, std::string_view off = {}) {
        iconButton(id + name, sign, {x + static_cast<float>(i) * step, y, wide, 26}, tip, [this, change = std::move(change)] { typeSet(change, false); }, on, off, 17);
    };
    const auto flag = [&](const char* k) { return now.at(k).asBool(); };
    const std::string caps = now.at("caps").asString(), script = now.at("script").asString();
    key(0, "bolder", "type-bold", "Faux Bold (Ctrl+Shift+B)", flag("bolder"), object({{"bolder", Json(!flag("bolder"))}}));
    key(1, "slanted", "type-slant", "Faux Italic (Ctrl+Shift+I)", flag("slanted"), object({{"slanted", Json(!flag("slanted"))}}));
    key(2, "caps", "caps-all", "All Caps (Ctrl+Shift+K)", caps == "all", object({{"caps", Json(caps == "all" ? "asis" : "all")}}));
    key(3, "small", "caps-small", "Small Caps (Ctrl+Shift+H)", caps == "small", object({{"caps", Json(caps == "small" ? "asis" : "small")}}));
    key(4, "super", "raise-super", "Superscript", script == "super", object({{"script", Json(script == "super" ? "normal" : "super")}}));
    key(5, "sub", "raise-sub", "Subscript", script == "sub", object({{"script", Json(script == "sub" ? "normal" : "sub")}}));
    key(6, "underline", "underlined", "Underline (Ctrl+Shift+U)", flag("underline"), object({{"underline", Json(!flag("underline"))}}));
    key(7, "struck", "struck", "Strikethrough", flag("struck"), object({{"struck", Json(!flag("struck"))}}));
    y += 32;
    for (std::size_t i = 0; i < kFeatures.size(); ++i) {
        const Feature& f = kFeatures[i];
        const bool on = featureOn(now, f.tag, f.own), can = fontHas(now, f.tag);
        key(static_cast<int>(i), f.tag, f.icon, f.name, on && can, object({{"feature", Json(std::string(on ? f.own ? "-" : "" : f.own ? "" : "+") + f.tag)}}), can ? "" : "This font has none");
    }
    y += 34;
    const std::string language = now.at("language").asString();
    {
        const Rect b{x, y, half, h};
        std::string name = "Automatic";
        for (const auto& [k, n] : kLanguages) if (language == k) name = n;
        dropdown(id + "language", name, b, [this, b, language] {
            std::vector<Row> rows;
            for (const auto& [k, n] : kLanguages) { Row q; q.label = n; q.ui = k; q.check = language == k ? "on" : ""; rows.push_back(std::move(q)); }
            openMenu(std::move(rows), b.x, b.bottom() + 4, [this](const Row& q) { typeSet(object({{"language", Json(q.ui)}}), false); });
        });
    }
    {
        const Rect b{x + half + 10, y, half, h};
        const bool sharp = now.at("sharp").asBool();
        dropdown(id + "soft", sharp ? "None" : "Smooth", b, [this, b, sharp] {
            std::vector<Row> rows(2);
            rows[0].label = "None"; rows[0].check = sharp ? "on" : "";
            rows[1].label = "Smooth"; rows[1].check = sharp ? "" : "on";
            openMenu(std::move(rows), b.x, b.bottom() + 4, [this](const Row& q) { typeSet(object({{"sharp", Json(q.label == "None")}}), false); });
        });
    }
    return y + 34;
}
bool Editor::featureOn(const Json& now, std::string_view tag, bool own) {
    const std::string all = " " + now.at("features").asString() + " ", t(tag);
    if (all.find(" -" + t) != std::string::npos) return false;
    return own || all.find(" " + t) != std::string::npos;
}
bool Editor::fontHas(const Json& now, std::string_view tag) {
    const std::string key = now.at("family").asString() + "\n" + std::to_string(static_cast<int>(now.at("weight").asNumber())) + (now.at("italic").asBool() ? "i" : "");
    auto it = m_fontFeatures.find(key);
    if (it == m_fontFeatures.end()) {
        auto j = Json::parse(qd_photo_font_json(now.at("family").asString().c_str(), static_cast<int>(now.at("weight").asNumber()), now.at("italic").asBool()));
        it = m_fontFeatures.emplace(key, j ? std::move(*j) : Json::object()).first;
    }
    for (const Json& f : it->second.at("features").asArray()) if (f.asString() == tag) return true;
    return false;
}
void Editor::typeColour(const std::string& now) {
    Form f;
    f.title = "Color";
    FormItem i;
    i.kind = FormKind::Colour;
    i.key = "colour";
    i.label = "Text Color";
    i.text = now;
    f.items.push_back(i);
    f.changed = [this](Form& k, const std::string& key) { if (key.empty()) typeSet(object({{"colour", Json(k.find("colour")->text)}}), true); };
    f.done = [this](Form& k) { typeSet(object({{"colour", Json(k.find("colour")->text)}}), false); return true; };
    f.cancelled = [this, now] { typeSet(object({{"colour", Json(now)}}), true); };
    openForm(std::move(f));
}
void Editor::drawCharacter(const Rect& r) {
    m_c->pushClip(r);
    const float end = typeLetters("char:", r.x + 12, r.y + 10 - m_characterScroll, r.w - 24);
    m_c->popClip();
    const float content = end + m_characterScroll - r.y + 6;
    m_characterScroll = std::clamp(m_characterScroll, 0.0f, std::max(0.0f, content - r.h));
    scrollbar("character.scroll", r, content, m_characterScroll);
}

// ---------------------------------------------------------------- Paragraph
// The side a line of the text begins at.
std::string_view Editor::typeSide() {
    const std::string way = typeNow().at("way").asString();
    if (way == "auto" && typeLayer()) {
        const auto& lines = typePlaces().at("lines").asArray();
        if (!lines.empty()) return lines[lineOf(m_typing ? chosen().first : 0)].at("rtl").asBool() ? "right" : "left";
    }
    return way == "rtl" ? "right" : "left";
}
float Editor::typeParagraph(const std::string& id, float x, float y, float w) {
    const Json now = typeNow();
    const Json* l = typeLayer();
    const std::string fill = now.at("fill").asString();
    std::string align = now.at("align").asString();
    const bool rtl = typeSide() == "right";  // the start of a line is the side its language begins at
    if (align == "start") align = rtl ? "right" : "left";
    if (align == "end") align = rtl ? "left" : "right";
    const bool boxed = l ? l->at("text").at("boxWidth").asNumber() > 0 : true;
    const float step = w / 7, wide = std::min(32.0f, step - 1);
    const std::string_view line = boxed ? "" : "Only a paragraph in a box has two edges";
    int i = 0;
    for (const auto& [k, sign, tip] : std::initializer_list<std::array<const char*, 3>>{{"left", "align-l", "Left align (Ctrl+Shift+L)"}, {"center", "align-c", "Center (Ctrl+Shift+C)"}, {"right", "align-r", "Right align (Ctrl+Shift+R)"}})
        iconButton(id + "align:" + k, sign, {x + static_cast<float>(i++) * step, y, wide, 26}, tip, [this, a = std::string(k)] { typeSet(object({{"align", Json(a)}}), false); }, fill == "no" && align == k, {}, 17);
    // By the side one sees, as with the others.
    for (const auto& [k, sign, tip] : std::initializer_list<std::array<const char*, 3>>{{rtl ? "end" : "start", "fill-start", "Justify, last line left"}, {"center", "fill-center", "Justify, last line centered"}, {rtl ? "start" : "end", "fill-end", "Justify, last line right"}, {"all", "align-j", "Justify all (Ctrl+Shift+F)"}})
        iconButton(id + "fill:" + k, sign, {x + static_cast<float>(i++) * step, y, wide, 26}, tip, [this, a = std::string(k)] { typeSet(object({{"fill", Json(a)}}), false); }, fill == k, line, 17);
    y += 36;
    const float half = (w - 10) / 2, h = 26;
    const auto one_ = [&](const char* key, const char* sign, const char* tip, bool second) {
        dial(id + key, sign, tip, {second ? x + half + 10 : x, y, half, h}, now.at(key).asNumber(), -5000, 5000, 1, "px", [this, key](double v, bool live) { typeSet(object({{key, Json(v)}}), live); });
    };
    one_("left", "indent-left", "Indent from the left", false);
    one_("right", "indent-right", "Indent from the right", true);
    y += 32;
    one_("first", "indent-first", "Indent of the first line", false);
    y += 32;
    one_("before", "space-before", "Space before the paragraph", false);
    one_("after", "space-after", "Space after it", true);
    y += 38;
    const std::string way = now.at("way").asString();
    text("Direction", {x, y, 80, h}, 12, C::textMuted);
    for (const auto& [k, sign, tip, n] : std::initializer_list<std::tuple<const char*, const char*, const char*, int>>{{"ltr", "way-ltr", "Left to right", 0}, {"rtl", "way-rtl", "Right to left", 1}})
        iconButton(id + "way:" + k, sign, {x + w - 68 + static_cast<float>(n) * 35, y, 33, 26}, std::string(tip) + (way == k ? "; press again for automatic" : ""), [this, a = std::string(way == k ? "auto" : k)] { typeSet(object({{"way", Json(a)}}), false); }, way == k || (way == "auto" && rtl == (n == 1)), {}, 17);
    y += 34;
    {
        const double kashida = now.at("kashida").asNumber();
        constexpr std::array<std::pair<double, const char*>, 4> all{{{0, "None"}, {0.35, "Short"}, {0.7, "Medium"}, {1, "Long"}}};
        const char* name = "None";
        double least = 9;
        for (const auto& [v, n] : all) if (std::fabs(v - kashida) < least) { least = std::fabs(v - kashida); name = n; }
        text("Kashidas", {x, y, 90, h}, 12, C::textMuted);
        const Rect b{x + half + 10, y, half, h};
        dropdown(id + "kashida", name, b, [this, b, all, name] {
            std::vector<Row> rows;
            for (const auto& [v, n] : all) { Row q; q.label = n; q.args = object({{"kashida", Json(v)}}); q.check = q.label == name ? "on" : ""; rows.push_back(std::move(q)); }
            openMenu(std::move(rows), b.x, b.bottom() + 4, [this](const Row& q) {
                Json j = q.args;
                if (j.at("kashida").asNumber() > 0 && typeNow().at("fill").asString() == "no") j["fill"] = Json("start");  // letters stretch to reach an edge
                typeSet(j, false);
            });
        }, line);
        y += 34;
        const std::string digits = now.at("digits").asString();
        text("Digits", {x, y, 90, h}, 12, C::textMuted);
        const Rect d{x + half + 10, y, half, h};
        const char* shown = kDigits.front().second;
        for (const auto& [k, n] : kDigits) if (digits == k) shown = n;
        dropdown(id + "digits", shown, d, [this, d, digits] {
            std::vector<Row> rows;
            for (const auto& [k, n] : kDigits) { Row q; q.label = n; q.ui = k; q.check = digits == k ? "on" : ""; rows.push_back(std::move(q)); }
            openMenu(std::move(rows), d.x, d.bottom() + 4, [this](const Row& q) { typeSet(object({{"digits", Json(q.ui)}}), false); });
        });
    }
    y += 34;
    checkbox(id + "hyphens", "Hyphenate", x, y, 22, now.at("hyphens").asBool(), [this, on = now.at("hyphens").asBool()] { typeSet(object({{"hyphens", Json(!on)}}), false); });
    return y + 30;
}
void Editor::drawParagraph(const Rect& r) {
    m_c->pushClip(r);
    const float end = typeParagraph("para:", r.x + 12, r.y + 10 - m_paragraphScroll, r.w - 24);
    m_c->popClip();
    const float content = end + m_paragraphScroll - r.y + 6;
    m_paragraphScroll = std::clamp(m_paragraphScroll, 0.0f, std::max(0.0f, content - r.h));
    scrollbar("paragraph.scroll", r, content, m_paragraphScroll);
}

// ---------------------------------------------------------------- Glyphs
void Editor::putGlyph(unsigned glyph, char32_t letter, const std::string& feature) {
    if (!m_typing) { const Json* l = typeLayer(); if (!l) { say("Write a text first, then put a glyph into it"); return; } typeBegin(static_cast<std::uint32_t>(l->at("id").asNumber()), ~std::size_t{0}, ~std::size_t{0}); if (!m_typing) return; }
    auto [from, to] = chosen();
    if (!feature.empty()) {  // another shape for the letter that is chosen
        if (from == to) { if (from == 0) return; --from; }
        keepWriting();
        run("text.set", object({{"id", Json(static_cast<double>(m_typing->id))}, {"from", Json(static_cast<double>(from))}, {"to", Json(static_cast<double>(from + 1))}, {"glyph", Json(static_cast<double>(glyph))}, {"live", Json(true)}}));
    } else {
        if (!letter) m_typing->next["glyph"] = Json(static_cast<double>(glyph));
        typeIn(utf8(letter ? letter : U'\uFFFC'), from, to);
    }
    const std::pair used{glyph, letter};
    std::erase(m_glyphsUsed, used);
    m_glyphsUsed.insert(m_glyphsUsed.begin(), used);
    if (m_glyphsUsed.size() > 24) m_glyphsUsed.pop_back();
}
void Editor::glyphCell(const std::string& id, const Rect& r, const Json& now, unsigned glyph, char32_t letter, const std::string& name, const std::string& feature) {
    const float f = m_c->scale().factor();
    const int w = std::max(1, static_cast<int>(r.w * f)), h = std::max(1, static_cast<int>(r.h * f));
    const std::string family = now.at("family").asString();
    const int weight = static_cast<int>(now.at("weight").asNumber());
    const bool leans = now.at("italic").asBool();
    lit(r, 3, id);
    m_c->strokeRect(r, 1, C::divider);
    const std::string key = family + "|" + std::to_string(weight) + (leans ? "i" : "") + "|" + std::to_string(glyph) + "|" + std::to_string(w) + "x" + std::to_string(h);
    auto it = m_glyphPictures.find(key);
    if (it == m_glyphPictures.end()) {
        if (m_motion && ++m_glyphsMade > 60) { m_again = true; return; }  // a page of them comes in a few frames, not in one long one
        if (m_glyphPictures.size() > 4000) m_glyphPictures.clear();
        std::vector<std::uint8_t> cover(static_cast<std::size_t>(w) * h);
        if (!qd_photo_glyph(family.c_str(), weight, leans, glyph, w, h, cover.data())) return;
        it = m_glyphPictures.emplace(key, Pixels{w, h, std::move(cover)}).first;
    }
    const Color c = m_painter.tone(C::text);
    std::vector<std::uint8_t> px(it->second.rgba.size() * 4);
    for (std::size_t i = 0; i < it->second.rgba.size(); ++i) { px[i * 4] = static_cast<std::uint8_t>(c.rgba >> 24); px[i * 4 + 1] = static_cast<std::uint8_t>(c.rgba >> 16); px[i * 4 + 2] = static_cast<std::uint8_t>(c.rgba >> 8); px[i * 4 + 3] = it->second.rgba[i]; }
    m_c->drawImage(px.data(), w, h, w * 4, r);
    Hit& k = hit(r, id);
    std::array<char, 16> code{};
    if (letter) std::snprintf(code.data(), code.size(), "U+%04X", static_cast<unsigned>(letter));
    k.tip = (letter ? std::string(code.data()) : "Glyph " + std::to_string(glyph)) + (name.empty() ? "" : "  " + name) + (feature.empty() ? "  Double-click puts it in" : "  " + feature);
    k.down = [this, glyph, letter, feature](const Mouse& m) { if (m.twice || !feature.empty()) putGlyph(glyph, letter, feature); };
}
void Editor::drawGlyphs(const Rect& r) {
    const Json now = typeNow();
    m_glyphsMade = 0;
    const float x = r.x + 12, w = r.w - 24;
    float y = r.y + 8;
    typeFamily("glyphs:", {x, y, w * 0.6f - 4, 26});
    typeStyle("glyphs:", {x + w * 0.6f + 4, y, w * 0.4f - 4, 26});
    y += 32;
    const std::string only_ = m_glyphsOnly.empty() ? "all" : m_glyphsOnly;
    const bool shapes = only_ == "shapes";
    {
        const Rect b{x, y, w, 26};
        std::string name = "Alternates for Selection";
        for (const Block& k : kBlocks) if (only_ == k.id) name = k.name;
        dropdown("glyphs:block", name, b, [this, b, only_] {
            std::vector<Row> rows;
            Row first;
            first.label = "Alternates for Selection"; first.ui = "shapes"; first.check = only_ == "shapes" ? "on" : "";
            rows.push_back(first);
            for (const Block& k : kBlocks) { Row q; q.label = k.name; q.ui = k.id; q.check = only_ == k.id ? "on" : ""; rows.push_back(std::move(q)); }
            openMenu(std::move(rows), b.x, b.bottom() + 4, [this](const Row& q) { m_glyphsOnly = q.ui; m_glyphScroll = 0; });
        });
        y += 34;
    }
    struct Cell { unsigned glyph; char32_t letter; std::string name, feature; };
    std::vector<Cell> cells;
    if (shapes) {
        const Json* l = typeLayer();
        if (l && m_typing) {
            auto [from, to] = chosen();
            if (from == to && from > 0) --from;
            const std::string key = std::to_string(m_serial) + ":" + std::to_string(from);
            if (m_shapesOf != key) { m_shapesOf = key; auto j = Json::parse(qd_photo_alternates_json(photo(), static_cast<std::uint32_t>(l->at("id").asNumber()), static_cast<unsigned>(from))); m_shapes = j ? std::move(*j) : Json::array(); }
            for (const Json& a : m_shapes.asArray()) if (a.at("glyph").asNumber() > 0) cells.push_back({static_cast<unsigned>(a.at("glyph").asNumber()), 0, "", a.at("feature").asString().empty() ? "as it is" : a.at("feature").asString()});
        }
        if (cells.size() < 2) { text(!m_typing ? "Choose a letter in the text to see its other shapes" : "This letter has no other shape in this font", {x, y, w, 20}, 12, C::textFaint); if (cells.empty()) return; y += 26; }
    } else {
        (void)fontHas(now, "liga");
        const std::string key = now.at("family").asString() + "\n" + std::to_string(static_cast<int>(now.at("weight").asNumber())) + (now.at("italic").asBool() ? "i" : "");
        const Block* block = kBlocks.data();
        for (const Block& k : kBlocks) if (only_ == k.id) block = &k;
        for (const Json& g : m_fontFeatures[key].at("glyphs").asArray()) {
            const auto letter = static_cast<char32_t>(at(g, 1));
            if (std::string_view(block->id) == "none" ? letter != 0 : std::string_view(block->id) != "all" && (letter < block->from || letter > block->to)) continue;
            cells.push_back({static_cast<unsigned>(at(g, 0)), letter, g.asArray()[2].asString(), ""});
        }
        if (!m_glyphsUsed.empty()) {
            const int fit = std::max(1, static_cast<int>(w / 30));
            for (int i = 0; i < std::min<int>(fit, static_cast<int>(m_glyphsUsed.size())); ++i) glyphCell("glyph.used:" + std::to_string(i), {x + static_cast<float>(i) * w / static_cast<float>(fit), y, w / static_cast<float>(fit), 30}, now, m_glyphsUsed[static_cast<std::size_t>(i)].first, m_glyphsUsed[static_cast<std::size_t>(i)].second, "", "");
            y += 38;
        }
    }
    const Rect list{x, y, w - 8, r.bottom() - y - 34};
    const int across = std::max(2, static_cast<int>(list.w / m_glyphSize));
    const float side = list.w / static_cast<float>(across), content = std::ceil(static_cast<float>(cells.size()) / static_cast<float>(across)) * side;
    m_glyphScroll = std::clamp(m_glyphScroll, 0.0f, std::max(0.0f, content - list.h));
    m_c->pushClip(list);
    const auto first = static_cast<std::size_t>(m_glyphScroll / side) * static_cast<std::size_t>(across);
    for (std::size_t i = first; i < cells.size(); ++i) {
        const float cy = list.y - m_glyphScroll + static_cast<float>(i / static_cast<std::size_t>(across)) * side;
        if (cy >= list.bottom()) break;
        glyphCell("glyph:" + std::to_string(i), {list.x + static_cast<float>(i % static_cast<std::size_t>(across)) * side, cy, side, side}, now, cells[i].glyph, cells[i].letter, cells[i].name, cells[i].feature);
    }
    m_c->popClip();
    scrollbar("glyphs.scroll", {list.x, list.y, list.w + 12, list.h}, content, m_glyphScroll);
    const float fy = r.bottom() - 28;
    text(std::to_string(cells.size()) + (cells.size() == 1 ? " glyph" : " glyphs"), {x, fy, 110, 22}, 11, C::textFaint);
    icon("type", {r.right() - 146, fy + 5, 12, 12}, C::textMuted);
    slider("glyphs:size", {r.right() - 130, fy, 96, 22}, m_glyphSize, 26, 90, [this](double v, bool) { m_glyphSize = static_cast<float>(v); redraw(); });
    icon("type", {r.right() - 30, fy + 2, 18, 18}, C::textMuted);
}

// ---------------------------------------------------------------- looks kept by name
void Editor::recallTypeStyles() {
    m_typeStyles = object({{"letters", Json::array()}, {"paragraphs", Json::array()}});
    if (m_paths.settings.empty()) return;
    std::ifstream in(beside(m_paths.settings, "type-styles.json"), std::ios::binary);
    if (!in) return;
    if (auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {})); j && j->isObject() && j->at("letters").isArray() && j->at("paragraphs").isArray()) m_typeStyles = std::move(*j);
}
void Editor::keepTypeStyles() {
    if (m_paths.settings.empty()) return;
    std::error_code e;
    const auto to = beside(m_paths.settings, "type-styles.json");
    std::filesystem::create_directories(to.parent_path(), e);
    auto half = to;
    half += ".new";
    { std::ofstream out(half, std::ios::binary | std::ios::trunc); out << m_typeStyles.dump(0); if (!out.flush()) return; }
    std::filesystem::rename(half, to, e);
}
void Editor::drawTypeStyles(const Rect& r, bool paragraphs) {
    const char* kind = paragraphs ? "paragraphs" : "letters";
    const std::string id = std::string(kind) + ":";
    int& chosen_ = paragraphs ? m_paraStyle : m_charStyle;
    const auto count = static_cast<int>(m_typeStyles.at(kind).size());
    const auto look = [this, paragraphs] { const Json now = typeNow(); Json j = only(now, kLook); if (paragraphs) for (const char* k : kPara) j[k] = now.at(k); return j; };
    const Rect list{r.x, r.y + 4, r.w, r.h - 38};
    float& at_ = paragraphs ? m_paraStyleScroll : m_charStyleScroll;
    m_c->pushClip(list);
    float y = list.y - at_;
    for (int i = 0; i < count; ++i, y += 28) {
        const Json& s = m_typeStyles.at(kind).asArray()[static_cast<std::size_t>(i)];
        const Rect q{r.x + 6, y + 1, r.w - 12, 26};
        if (chosen_ == i) m_c->fillRoundRect(q, 4, C::controlRaised); else lit(q, 4, id + std::to_string(i));
        text(s.at("name").asString(), {q.x + 10, q.y, q.w * 0.55f, q.h}, 12, chosen_ == i ? C::textStrong : C::text);
        text(s.at("look").at("family").asString() + "  " + std::to_string(static_cast<int>(s.at("look").at("size").asNumber())), {q.x + q.w * 0.55f, q.y, q.w * 0.45f - 10, q.h}, 11, C::textFaint, 400, 2);
        if (q.bottom() < list.y || q.y > list.bottom()) continue;
        hit(q, id + std::to_string(i)).down = [this, i, kind, paragraphs](const Mouse& m) {
            (paragraphs ? m_paraStyle : m_charStyle) = i;
            const Json s_ = m_typeStyles.at(kind).asArray()[static_cast<std::size_t>(i)];
            if (m.twice) nameBrush("Rename Style", s_.at("name").asString(), [this, i, kind](const std::string& n) { m_typeStyles[kind].asArray()[static_cast<std::size_t>(i)]["name"] = Json(n); keepTypeStyles(); });
            else typeSet(s_.at("look"), false);
        };
    }
    m_c->popClip();
    if (!count) text(paragraphs ? "No paragraph styles yet" : "No character styles yet", {r.x + 14, r.y + 12, r.w - 28, 20}, 12, C::textFaint);
    scrollbar(id + "scroll", list, static_cast<float>(count) * 28, at_);
    const float fy = r.bottom() - 30;
    m_c->fillRect({r.x, fy - 4, r.w, 1}, C::divider);
    const std::string_view none = chosen_ < 0 || chosen_ >= count ? "Choose a style first" : "";
    iconButton(id + "again", "loop", {r.right() - 100, fy, 28, 26}, "Make the style look as the text does now", [this, kind, look, i = chosen_] { m_typeStyles[kind].asArray()[static_cast<std::size_t>(i)]["look"] = look(); keepTypeStyles(); redraw(); }, false, none);
    iconButton(id + "new", "new-layer", {r.right() - 70, fy, 28, 26}, "New style from the text", [this, kind, look, paragraphs] {
        nameBrush("New Style", (paragraphs ? "Paragraph Style " : "Character Style ") + std::to_string(m_typeStyles.at(kind).size() + 1), [this, kind, look, paragraphs](const std::string& n) {
            m_typeStyles[kind].push(object({{"name", Json(n)}, {"look", look()}}));
            (paragraphs ? m_paraStyle : m_charStyle) = static_cast<int>(m_typeStyles.at(kind).size()) - 1;
            keepTypeStyles();
        });
    });
    iconButton(id + "delete", "trash", {r.right() - 40, fy, 28, 26}, "Delete the style", [this, kind, paragraphs, i = chosen_] {
        auto& all = m_typeStyles[kind].asArray();
        all.erase(all.begin() + i);
        (paragraphs ? m_paraStyle : m_charStyle) = -1;
        keepTypeStyles();
        redraw();
    }, false, none);
}

// ---------------------------------------------------------------- the menu's part
void Editor::warpForm() {
    const Json* l = typeLayer();
    if (!l) return;
    finishTool(true);
    l = typeLayer();
    const Json id = l->at("id"), was = l->at("text").contains("warp") ? l->at("text").at("warp") : Json::object();
    Form f;
    f.title = "Warp Text";
    FormItem i;
    i.kind = FormKind::Choice;
    i.key = "style";
    i.label = "Style";
    i.text = was.contains("style") ? was.at("style").asString() : "arc";
    for (const auto& [k, n] : kWarpNames) i.choices.emplace_back(k, n);
    f.items.push_back(i);
    i = {};
    i.kind = FormKind::Choice;
    i.key = "way";
    i.label = "Way";
    i.text = was.at("upright").asBool() ? "down" : "across";
    i.choices = {{"across", "Horizontal"}, {"down", "Vertical"}};
    f.items.push_back(i);
    for (const auto& [k, n, v] : std::initializer_list<std::tuple<const char*, const char*, double>>{{"bend", "Bend", was.at("bend").asNumber(0.5)}, {"across", "Horizontal Distortion", was.at("across").asNumber()}, {"down", "Vertical Distortion", was.at("down").asNumber()}}) {
        i = {};
        i.key = k;
        i.label = n;
        i.unit = "%";
        i.min = -100;
        i.max = 100;
        i.value = std::round(v * 100);
        f.items.push_back(i);
    }
    previewCommand("text.set", [id](const Form& k) {
        return object({{"id", id}, {"label", Json("Warp Text")}, {"warp", object({{"style", Json(k.find("style")->text)}, {"upright", Json(k.find("way")->text == "down")}, {"bend", Json(k.number("bend") / 100)}, {"across", Json(k.number("across") / 100)}, {"down", Json(k.number("down") / 100)}})}});
    }, std::move(f));
    if (m_form && m_form->changed) m_form->changed(*m_form, "");  // the first look at it
}
bool Editor::typeAct(const std::string& ui, const Json& args) {
    const auto is = [&](std::string_view s) { return ui == s; };
    if (is("type.warp")) warpForm();
    else if (is("type.set")) { Json j = args; typeSet(std::move(j), false); }
    else if (is("type.feature")) {
        const std::string tag = args.at("tag").asString();
        const bool own = std::ranges::any_of(kFeatures, [&](const Feature& f) { return tag == f.tag && f.own; }), on = featureOn(typeNow(), tag, own);
        typeSet(object({{"feature", Json(std::string(on ? own ? "-" : "" : own ? "" : "+") + tag)}}), false);
    } else if (is("type.turn")) typeSet(object({{"vertical", Json(!typeNow().at("vertical").asBool())}}), false);
    else if (is("type.panels")) { const bool on = shown("character") || shown("paragraph"); if (on) { if (Group* g = groupOf("character")) g->open = false; remind(); redraw(); } else show("character"); }
    else if (is("type.select")) { if (const Json* l = typeLayer()) { const auto id = static_cast<std::uint32_t>(l->at("id").asNumber()); finishTool(true); setTool("type"); typeBegin(id, ~std::size_t{0}, 0); } }
    else return false;
    return true;
}
bool Editor::typeChecked(const Row& k) const {
    const Json now = typeNow();
    if (k.ui == "type.feature") { const std::string tag = k.args.at("tag").asString(); return featureOn(now, tag, std::ranges::any_of(kFeatures, [&](const Feature& f) { return tag == f.tag && f.own; })); }
    if (k.ui != "type.set") return false;
    return std::ranges::all_of(k.args.asObject(), [&](const auto& p) { return now.at(p.first).dump(0) == p.second.dump(0); });
}

}  // namespace foto
