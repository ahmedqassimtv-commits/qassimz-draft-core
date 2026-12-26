// Masks in Color Mode: made and moved on the picture itself, listed with their numbers in Properties, followed through
// the shot. What a mask chooses is shown the way it is judged: a colour's on grey, an object's under a tint.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>
#include <mutex>
#include <thread>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
constexpr const char* kMode = "fx.color.mode";
constexpr const char* kOpacityMask = "fx.opacity.mask";
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }

struct V { double x = 0, y = 0; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y}; }
V operator*(V a, double k) { return {a.x * k, a.y * k}; }
double length(V a) { return std::hypot(a.x, a.y); }
struct Knot { V at, in, out; };
using Outline = std::vector<Knot>;

std::vector<Outline> parseShape(const std::string& s) {
    std::vector<Outline> out;
    const char* at = s.c_str();
    if (!*at) return out;
    out.emplace_back();
    while (*at) {
        double v[6]{};
        int n = 0;
        while (n < 6) {
            char* end = nullptr;
            v[n] = std::strtod(at, &end);
            if (end == at) return {};
            ++n;
            at = end;
            if (*at != ',') break;
            ++at;
        }
        out.back().push_back({{v[0], v[1]}, {v[2], v[3]}, {v[4], v[5]}});
        if (*at == '|') out.emplace_back();
        else if (*at != ';') break;
        ++at;
    }
    return out;
}
std::string shapeText(const std::vector<Outline>& s) {
    std::string out;
    const auto put = [&](double v) {  // whatever the language, a point and not a comma
        const long long h = std::llround(v * 100);
        char b[40];
        std::snprintf(b, sizeof b, "%s%lld.%02lld", h < 0 ? "-" : "", std::llabs(h) / 100, std::llabs(h) % 100);
        out += b;
    };
    for (std::size_t o = 0; o < s.size(); ++o) {
        if (o) out += '|';
        for (std::size_t i = 0; i < s[o].size(); ++i) {
            if (i) out += ';';
            const Knot& k = s[o][i];
            put(k.at.x), out += ',', put(k.at.y);
            for (const double v : {k.in.x, k.in.y, k.out.x, k.out.y}) out += ',', put(v);
        }
    }
    return out;
}
V along(const Knot& a, const Knot& b, double t) {
    const double u = 1 - t;
    return a.at * (u * u * u) + (a.at + a.out) * (3 * u * u * t) + (b.at + b.in) * (3 * u * t * t) + b.at * (t * t * t);
}
std::vector<Outline> eachPoint(std::vector<Outline> s, const std::function<V(V)>& to) {
    for (auto& o : s)
        for (Knot& k : o) {
            const V at = to(k.at), in = to(k.at + k.in), out = to(k.at + k.out);
            k = {at, in - at, out - at};
        }
    return s;
}
Outline ellipseOf(V c, V r) {
    const double k = 0.5522848;
    return {{{c.x, c.y - r.y}, {-k * r.x, 0}, {k * r.x, 0}}, {{c.x + r.x, c.y}, {0, -k * r.y}, {0, k * r.y}}, {{c.x, c.y + r.y}, {k * r.x, 0}, {-k * r.x, 0}}, {{c.x - r.x, c.y}, {0, k * r.y}, {0, -k * r.y}}};
}
Outline rectangleOf(V a, V b) { return {{{a.x, a.y}, {}, {}}, {{b.x, a.y}, {}, {}}, {{b.x, b.y}, {}, {}}, {{a.x, b.y}, {}, {}}}; }

// From the clip's own picture to the window, and back.
struct Place {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    V to(V p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    V from(V p) const {
        const double det = a * d - b * c;
        p = p - V{e, f};
        return {(d * p.x - c * p.y) / det, (a * p.y - b * p.x) / det};
    }
    double scale() const { return std::sqrt(std::fabs(a * d - b * c)); }
};
Color hueColour(double turn, double sat, double value) {
    turn -= std::floor(turn);
    const auto part = [&](double n) {
        const double k = std::fmod(n + turn * 6, 6.0);
        return std::uint32_t(std::lround(255 * (value - value * sat * std::max(0.0, std::min({k, 4 - k, 1.0})))));
    };
    return Color{part(5) << 24 | part(3) << 16 | part(1) << 8 | 0xFF};
}
const char* kindName(const std::string& kind) {
    return kind == "object" ? "Object Mask" : kind == "ellipse" ? "Ellipse Mask" : kind == "rectangle" ? "Rectangle Mask" : kind == "pen" ? "Pen Mask" : kind == "hsl" ? "HSL Mask" : "Luminance Mask";
}
const char* kindIcon(const std::string& kind) {
    return kind == "object" ? "obj-mask" : kind == "ellipse" ? "ellipse" : kind == "rectangle" ? "rect" : kind == "pen" ? "pen" : kind == "hsl" ? "mask-hsl" : "mask-luma";
}

Place placeOf(const Json& info, const Rect& picture, int seqW, int seqH) {
    const double view = double(picture.w) / std::max(1, seqW);
    Place p;
    if (info.at("kind").asString() == "adjustment") return {view, 0, 0, view, double(picture.x), double(picture.y)};
    const double w = std::max(1.0, info.at("pictureWidth").asNumber()), h = std::max(1.0, info.at("pictureHeight").asNumber());
    const Json& m = info.at("motion");
    const auto pair = [&](const char* k, std::size_t i) { return m.at(k).asArray().at(i).asNumber(); };
    const double fit = std::min(seqW / w, seqH / h) * view, turn = m.at("rotation").asNumber() * 3.14159265358979 / 180, cs = std::cos(turn), sn = std::sin(turn);
    p.a = cs * fit * pair("scale", 0), p.b = sn * fit * pair("scale", 0), p.c = -sn * fit * pair("scale", 1), p.d = cs * fit * pair("scale", 1);
    const V anchor{w / 2 + pair("anchor", 0), h / 2 + pair("anchor", 1)}, at{picture.x + (seqW / 2.0 + pair("position", 0)) * view, picture.y + (seqH / 2.0 + pair("position", 1)) * view};
    p.e = at.x - (p.a * anchor.x + p.c * anchor.y), p.f = at.y - (p.b * anchor.x + p.d * anchor.y);
    return p;
}
}  // namespace

// What a thread does for the masks while the window stays alive: an object looked for, or a mask followed.
struct Editor::ColourWork {
    std::thread thread;
    std::atomic<bool> stop{false}, done{false};
    std::atomic<double> progress{0};
    bool tracking = false;
    std::mutex lock;
    std::string shape, error;
    std::vector<std::string> tracks;  // what was followed, for the window's thread to put in
    qd_id clip = 0, effect = 0, mask = 0;
    ~ColourWork() {
        stop = true;
        if (thread.joinable()) thread.join();
    }
};

void Editor::stopColourWork() {
    m_colourWork.reset();
    m_specWork.reset();
    m_seqPictureWork.reset(), m_seqPictures.clear();
    m_scopeWork.reset();  // it reads the project that is about to go
}

bool Editor::colourMode() const {
    return std::any_of(m_groups.begin(), m_groups.end(), [](const Group& g) { return std::find(g.panels.begin(), g.panels.end(), "color_controls") != g.panels.end(); });
}

// ---------------------------------------------------------------- changing the list
bool Editor::putMasks(const std::function<void(Json::Array&)>& change) {
    const qd_id fx = colourAdjust();
    if (!fx) return false;
    const Json* e = colourEffect();
    Json::Array list = e && e->contains("masks") ? e->at("masks").asArray() : Json::Array{};
    change(list);
    if (qd_effect_set_masks(m_project, m_seq, m_cm.clip, fx, Json(list).dump(0).c_str()) != 1) {
        say(std::string(qd_last_error()));
        return false;
    }
    colourChanged();
    return true;
}

void Editor::addMask(const std::string& kind, const std::string& shape, const Json& key) {
    Json m = Json::object();
    m["kind"] = kind;
    const Json* e = colourEffect();
    int n = 1;
    if (e && e->contains("masks"))
        for (const auto& o : e->at("masks").asArray()) n += o.at("kind").asString() == kind;
    m["name"] = shownText(kindName(kind)) + " (" + (n < 10 ? "0" : "") + std::to_string(n) + ")";
    if (!shape.empty()) {
        m["shape"] = Json::object();
        m["shape"]["value"] = shape;
        if (kind == "ellipse" || kind == "rectangle" || kind == "pen") m["feather"] = Json::object(), m["feather"]["value"] = std::round(m_cm.info.at("pictureHeight").asNumber(1080) / 40);
    } else m["key"] = key;
    beginStep();
    const bool made = putMasks([&](Json::Array& list) { list.push_back(m); });
    endStep();
    if (!made) return;
    if (const Json* now = colourEffect(); now && now->contains("masks")) m_cm.mask = idOf(now->at("masks").asArray().back().at("id"));
    m_cm.direct = true;
    if (!m_cm.any) m_cm.colourTab = true;
    m_focus = "program";  // Delete is for the mask now
    edited();
}

void Editor::changeMask(const char* key, const Json& value) {
    putMasks([&](Json::Array& list) {
        for (auto& m : list)
            if (idOf(m.at("id")) == m_cm.mask) m[key] = value;
    });
}

void Editor::setMaskKey(const std::vector<std::pair<const char*, double>>& values) {
    putMasks([&](Json::Array& list) {
        for (auto& m : list)
            if (idOf(m.at("id")) == m_cm.mask)
                for (const auto& [k, v] : values) m["key"][k] = v;
    });
}

double Editor::maskClock() const { return std::max(0.0, m_position - m_cm.info.at("start").asNumber(0)); }

void Editor::setMaskShape(const std::string& shape) {
    const Json* m = colourMask();
    if (!m) return;
    const bool keyed = m->at("shape").contains("keys");
    if (qd_mask_set_shape(m_project, m_seq, m_cm.clip, m_cm.effect, m_cm.mask, shape.c_str(), keyed ? maskClock() : -1) == 1) colourChanged();
}

void Editor::setMaskValue(const char* what, double v) {
    const Json* m = colourMask();
    if (!m) return;
    const bool keyed = m->at(what).contains("keys");
    if (qd_mask_set_value(m_project, m_seq, m_cm.clip, m_cm.effect, m_cm.mask, what, v, keyed ? maskClock() : -1) == 1) colourChanged();
}

// A place pressed on the picture, for the grade: the colour there before the adjustment that asks.
void Editor::pickedForMask(const std::string& what, float x, float y) {
    if (!m_cm.info.isObject()) return;
    const Place place = placeOf(m_cm.info, m_picture, m_seqW, m_seqH);
    const V at = place.from({x, y});
    double r = 0, g = 0, b = 0;
    if (qd_effect_input_color(m_project, m_seq, m_cm.clip, colourAdjust(), m_position, at.x, at.y, &r, &g, &b) != 1) return say(std::string(qd_last_error()));
    if (what == "cm-white") {
        const auto light = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        double t = 0, i = 0;
        qd_white_balance_for(light(r), light(g), light(b), &t, &i);
        beginStep();
        setColour("temperature", std::clamp(t, -100.0, 100.0));
        setColour("tint", std::clamp(i, -100.0, 100.0));
        endStep();
        edited();
        return;
    }
    maskColour(what, r, g, b);
}

std::array<double, 6> Editor::placeOnPicture(const Json& info) const {
    const Place p = placeOf(info, m_picture, m_seqW, m_seqH);
    return {p.a, p.b, p.c, p.d, p.e, p.f};
}

bool Editor::clipPoint(float x, float y, double& px, double& py) const {
    if (!m_clipInfo.isObject() || m_picture.w < 1) return false;
    const V at = placeOf(m_clipInfo, m_picture, m_seqW, m_seqH).from({x, y});
    px = at.x, py = at.y;
    return std::isfinite(px) && std::isfinite(py);
}
bool Editor::screenPoint(double px, double py, float& x, float& y) const {
    if (!m_clipInfo.isObject() || m_picture.w < 1) return false;
    const V at = placeOf(m_clipInfo, m_picture, m_seqW, m_seqH).to({px, py});
    x = float(at.x), y = float(at.y);
    return std::isfinite(x) && std::isfinite(y);
}

// A colour taken from the picture: r, g, b in code values.
void Editor::maskColour(const std::string& what, double r, double g, double b) {
    const double hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo, luma = (0.2126 * r + 0.7152 * g + 0.0722 * b) * 100, sat = hi > 0 ? d / hi * 100 : 0;
    double hue = d < 1e-6 ? 0 : hi == r ? (g - b) / d : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d;
    hue = std::fmod(hue * 60 + 360, 360.0);
    if (what == "cm-hue") return addHue(hue);
    const auto around = [](double v, double by) { return std::pair{std::max(0.0, v - by), std::min(100.0, v + by)}; };
    if (what == "cm-new-hsl" || what == "cm-new-luma") {
        Json k = Json::object();
        const auto [l0, l1] = around(luma, 14);
        k["lumaLow"] = l0, k["lumaHigh"] = l1, k["lumaSoft"] = 8.0;
        if (what == "cm-new-hsl") {
            const auto [s0, s1] = around(sat, 16);
            k["hue"] = hue, k["hueRange"] = d < 0.02 ? 180.0 : 11.0, k["hueSoft"] = 8.0, k["satLow"] = s0, k["satHigh"] = s1, k["satSoft"] = 8.0;
        }
        addMask(what == "cm-new-hsl" ? "hsl" : "luma", "", k);
        return;
    }
    const Json* m = colourMask();
    if (!m || !m->contains("key")) return;
    const Json k = m->at("key");
    const auto num = [&](const char* n) { return k.at(n).asNumber(); };
    double away = std::remainder(hue - num("hue"), 360.0);
    beginStep();
    if (what == "cm-key-set") {
        const auto [s0, s1] = around(sat, 16);
        const auto [l0, l1] = around(luma, 14);
        setMaskKey({{"hue", hue}, {"hueRange", 11}, {"hueSoft", 8}, {"satLow", s0}, {"satHigh", s1}, {"lumaLow", l0}, {"lumaHigh", l1}});
    } else if (what == "cm-key-add") {  // each range reaches as far as the colour, and no further
        double h = num("hue"), range = num("hueRange");
        if (std::fabs(away) > range && range < 179) {
            const double grow = (std::fabs(away) - range) / 2 + 1;
            h = std::fmod(h + (away > 0 ? grow : -grow) + 360, 360.0), range = std::min(180.0, range + grow);
        }
        setMaskKey({{"hue", h}, {"hueRange", range}, {"satLow", std::min(num("satLow"), std::max(0.0, sat - 3))}, {"satHigh", std::max(num("satHigh"), std::min(100.0, sat + 3))},
                    {"lumaLow", std::min(num("lumaLow"), std::max(0.0, luma - 3))}, {"lumaHigh", std::max(num("lumaHigh"), std::min(100.0, luma + 3))}});
    } else {  // taken out along the range where that costs the least
        struct Way { double cost; std::vector<std::pair<const char*, double>> to; };
        std::vector<Way> ways;
        const auto cut = [&](const char* low, const char* high, double v) {
            const double a = num(low), z = num(high), wide = std::max(z - a, 1e-3);
            if (v < a || v > z) return;
            if (v - a < z - v) ways.push_back({(v - a) / wide, {{low, std::min(z, v + 4)}}});
            else ways.push_back({(z - v) / wide, {{high, std::max(a, v - 4)}}});
        };
        cut("satLow", "satHigh", sat);
        cut("lumaLow", "lumaHigh", luma);
        if (const double range = num("hueRange"); range < 179 && std::fabs(away) <= range) {
            const double keep = (range + std::fabs(away) - 2) / 2;  // the far side of the colour stays
            ways.push_back({1 - keep / range, {{"hue", std::fmod(num("hue") - (away > 0 ? 1 : -1) * (range - keep) + 360, 360.0)}, {"hueRange", std::max(1.0, keep)}}});
        }
        if (!ways.empty()) setMaskKey(std::min_element(ways.begin(), ways.end(), [](const Way& p, const Way& q) { return p.cost < q.cost; })->to);
    }
    endStep();
    edited();
}

// ---------------------------------------------------------------- away from the window's thread
void Editor::findObject(const std::vector<std::pair<double, double>>& points, bool take) {
    if (m_colourWork && !m_colourWork->done) return;
    const Json* m = colourMask();
    const bool more = m && m->at("kind").asString() == "object";
    const std::string before = more ? m->at("shapeNow").asString() : "";
    if (!take && !more) return;
    std::vector<double> xy;
    for (const auto& [x, y] : points) xy.push_back(x), xy.push_back(y);
    auto work = std::make_shared<ColourWork>();
    work->clip = m_cm.clip, work->effect = m_cm.effect, work->mask = more ? m_cm.mask : 0;
    ColourWork* w = work.get();
    w->thread = std::thread([w, p = m_project, seq = m_seq, clip = m_cm.clip, at = m_position, xy = std::move(xy), take, before] {
        const std::string got = qd_object_find(p, seq, clip, at, xy.data(), int(xy.size() / 2), take ? 1 : 0, before.empty() ? nullptr : before.c_str());
        {
            std::lock_guard l(w->lock);
            w->shape = got;
            if (got.empty()) w->error = qd_last_error();
        }
        w->done = true;
    });
    m_colourWork = std::move(work);
    say(shownText("Finding the object…"));
}

void Editor::trackMask(int way) {
    if (m_colourWork && !m_colourWork->done) { m_colourWork->stop = true; return; }
    const Json* m = colourMask();
    if (!m || !m->contains("shape")) return;
    const double start = m_cm.info.at("start").asNumber(), end = start + m_cm.info.at("duration").asNumber(), frame = 1 / std::max(1.0, m_fps), at = std::clamp(m_position, start, end - frame / 2);
    std::vector<std::pair<double, double>> runs;
    if (way == -2 || way == 0) runs.emplace_back(at, start);
    if (way == 2 || way == 0) runs.emplace_back(at, end);
    if (way == -1) runs.emplace_back(at, std::max(start, at - frame));
    if (way == 1) runs.emplace_back(at, std::min(end - frame / 2, at + frame));
    if (std::abs(way) == 1) seek(runs[0].second);
    auto work = std::make_shared<ColourWork>();
    ColourWork* w = work.get();
    w->tracking = true;
    w->clip = m_cm.clip, w->effect = m_cm.effect, w->mask = m_cm.mask;
    const int how = prefBool("Mask Tracking", "Position Only", false) ? 0 : 1, better = prefBool("Mask Tracking", "Better Quality", true) ? 1 : 0;
    w->thread = std::thread([w, p = m_project, seq = m_seq, runs, how, better] {
        struct Part { ColourWork* w; double from, share; };
        for (std::size_t i = 0; i < runs.size() && !w->stop; ++i) {
            Part part{w, double(i) / double(runs.size()), 1 / double(runs.size())};
            const std::string got = qd_mask_track(p, seq, w->clip, w->effect, w->mask, runs[i].first, runs[i].second, how, better, [](double done, void* u) {
                auto* q = static_cast<Part*>(u);
                q->w->progress = q->from + done * q->share;
                return q->w->stop ? 0 : 1;
            }, &part);
            std::lock_guard l(w->lock);
            if (!got.empty()) w->tracks.push_back(got);
            else if (!w->stop && std::fabs(runs[i].first - runs[i].second) > 1e-3) w->error = qd_last_error();
        }
        w->done = true;
    });
    m_colourWork = std::move(work);
    m_host.invalidate();
}

// Called with the timer: what a thread found goes in.
void Editor::colourTick() {
    if (!m_colourWork) return;
    m_host.invalidate();
    if (!m_colourWork->done || m_drag) return;
    const auto w = std::move(m_colourWork);
    if (w->thread.joinable()) w->thread.join();
    readColour();
    if (!w->error.empty()) say(shownText(w->error));
    else say("");
    if (w->clip != m_cm.clip) return;
    if (!w->tracking && !w->shape.empty()) {
        if (w->mask) {
            m_cm.effect = w->effect, m_cm.mask = w->mask;
            readColour();
            setMaskShape(w->shape);
            edited();
        } else addMask("object", w->shape, {});
    } else if (w->tracking) {
        beginStep();
        for (const auto& t : w->tracks)
            if (qd_mask_take_track(m_project, m_seq, w->clip, w->effect, w->mask, t.c_str()) != 1) say(shownText(std::string(qd_last_error())));
        endStep();
        colourChanged();
        edited();
    }
}

// ---------------------------------------------------------------- on the picture
void Editor::paintMasksOnPicture() {
    if (m_cm.any && !colourMode()) readColour();
    if ((!colourMode() && !m_cm.any) || !m_cm.info.isObject() || m_picture.w < 40 || playing()) return;
    const Rect pic = m_picture;
    const Place place = placeOf(m_cm.info, pic, m_seqW, m_seqH);
    if (!(std::fabs(place.scale()) > 1e-6)) return;
    const Json* m = colourMask();
    const std::string kind = m ? m->at("kind").asString() : "";
    const bool drawnKind = m && m->contains("shapeNow");
    const bool shown = m && m_cm.direct && m_cm.knob.empty();

    // What it chooses
    const std::string over = prefString("Masks", "Overlay", "None");
    if (shown && (!drawnKind || kind == "object" || over != "None")) {
        const int w = std::clamp(int(pic.w), 32, 720), h = std::max(1, int(std::lround(double(w) * m_seqH / std::max(1, m_seqW))));
        const std::string key = std::to_string(m_cm.mask) + "@" + std::to_string(m_position) + "x" + std::to_string(w) + (drawnKind ? m->at("shapeNow").asString() : m->at("key").dump(0)) + m->dump(0).substr(0, 0) + (m->at("inverted").asBool(false) ? "i" : "") + over;
        if (m_cm.viewKey != key) {
            m_cm.viewKey = key;
            std::vector<unsigned char> k(std::size_t(w) * std::size_t(h));
            m_cm.view.clear();
            if (qd_mask_view(m_project, m_seq, m_cm.clip, m_cm.effect, m_cm.mask, m_position, w, h, k.data()) == 1) {
                m_cm.view.resize(k.size() * 4);
                m_cm.viewW = w, m_cm.viewH = h;
                for (std::size_t i = 0; i < k.size(); ++i) {
                    unsigned char* o = &m_cm.view[i * 4];
                    if (drawnKind) o[0] = over == "Green" || over == "Blue" ? 64 : 232, o[1] = over == "Green" ? 200 : 64, o[2] = over == "Blue" ? 232 : 84, o[3] = static_cast<unsigned char>(k[i] * 2 / 5);
                    else o[0] = o[1] = o[2] = 184, o[3] = static_cast<unsigned char>(255 - k[i]);
                }
            }
        }
        if (!m_cm.view.empty()) m_c->drawImage(m_cm.view.data(), m_cm.viewW, m_cm.viewH, m_cm.viewW * 4, pic);
    }

    m_c->pushClip(pic);
    const std::size_t first = m_nextHits.size();
    const bool making = m_cm.tool != "select";
    const auto screen = [&](V p) { const V q = place.to(p); return Canvas::Point{float(q.x), float(q.y)}; };
    const auto lines = [&](const std::vector<Outline>& s) {
        std::vector<std::vector<Canvas::Point>> out;
        for (const auto& o : s) {
            std::vector<Canvas::Point> line;
            for (std::size_t i = 0; i < o.size(); ++i) {
                const Knot &a = o[i], &z = o[(i + 1) % o.size()];
                const bool straight = length(a.out) < 1e-6 && length(z.in) < 1e-6;
                const int n = straight ? 1 : std::clamp(int(length(z.at - a.at) * place.scale() / 8), 2, 32);
                for (int t = 0; t < n; ++t) line.push_back(screen(along(a, z, double(t) / n)));
            }
            if (!line.empty()) line.push_back(line.front());
            out.push_back(std::move(line));
        }
        return out;
    };
    const Color ink = T(C::accent), under = rgba(0x000000A0);
    const auto dot = [&](Canvas::Point p, bool square, bool full) {
        m_c->fillRoundRect({p.x - 5, p.y - 5, 10, 10}, square ? 2.f : 5.f, under);
        m_c->fillRoundRect({p.x - 4, p.y - 4, 8, 8}, square ? 1.f : 4.f, full ? ink : rgb(0xFFFFFF));
    };

    // Making one: the whole picture is the place to press
    if (making) {
        auto& h = hit(pic, "cm:draw", Cursor::Cross);
        const std::string tool = m_cm.tool;
        if (tool == "hsl" || tool == "luma") h.down = [this, tool](const Mouse& mm) { m_pick = "cm-new-" + tool; colourPicked(mm.x, mm.y); m_cm.tool = "select"; };
        else if (tool == "ellipse" || tool == "rectangle") h.down = [this, tool, place](const Mouse& mm) {
            const V from = place.from({mm.x, mm.y});
            m_cm.rubber = {mm, mm};
            startDrag([this](const Mouse& now) { m_cm.rubber->second = now; }, [this, tool, place, from](const Mouse& now) {
                const Mouse start = m_cm.rubber->first;
                m_cm.rubber.reset();
                V to = place.from({now.x, now.y}), at = from;
                if (std::hypot(now.x - start.x, now.y - start.y) < 6) {  // pressed, not drawn: one of a useful size there
                    const double r = m_cm.info.at("pictureHeight").asNumber(1080) * 0.18;
                    at = from - V{r, r}, to = from + V{r, r};
                } else if (now.mods & ModShift) {
                    const double r = std::max(std::fabs(to.x - at.x), std::fabs(to.y - at.y));
                    to = at + V{to.x < at.x ? -r : r, to.y < at.y ? -r : r};
                }
                const V a{std::min(at.x, to.x), std::min(at.y, to.y)}, z{std::max(at.x, to.x), std::max(at.y, to.y)};
                addMask(tool, shapeText({tool == "ellipse" ? ellipseOf((a + z) * 0.5, (z - a) * 0.5) : rectangleOf(a, z)}), {});
                m_cm.tool = "select";
            }, Cursor::Cross);
        };
        else if (tool == "pen") h.down = [this, place](const Mouse& mm) {
            const V at = place.from({mm.x, mm.y});
            auto& path = m_cm.path;
            if (path.size() > 2) {
                const V f = place.to({path[0][0], path[0][1]});
                if (std::hypot(f.x - mm.x, f.y - mm.y) < 9) return closePath();
            }
            path.push_back({at.x, at.y, 0, 0, 0, 0});
            startDrag([this, place, at](const Mouse& now) {  // pulled while pressed: a curve
                const V to = place.from({now.x, now.y}) - at;
                auto& k = m_cm.path.back();
                k[2] = -to.x, k[3] = -to.y, k[4] = to.x, k[5] = to.y;
            }, nullptr, Cursor::Cross);
        };
        else if (tool == "object") h.down = [this, place](const Mouse& mm) {
            const bool take = m_cm.take != bool(mm.mods & ModAlt);
            m_cm.lassoLine = {{mm.x, mm.y}};
            startDrag([this](const Mouse& now) {
                if (m_cm.lasso) {
                    if (std::hypot(now.x - m_cm.lassoLine.back().x, now.y - m_cm.lassoLine.back().y) > 3) m_cm.lassoLine.push_back({now.x, now.y});
                } else m_cm.lassoLine.resize(1), m_cm.lassoLine.push_back({now.x, now.y});
            }, [this, place, take](const Mouse& now) {
                auto line = std::move(m_cm.lassoLine);
                m_cm.lassoLine.clear();
                const bool pressed = std::hypot(now.x - line[0].x, now.y - line[0].y) < 5 && line.size() < 4;
                if (pressed) line.resize(1);
                std::vector<std::pair<double, double>> points;
                for (const auto& p : line) { const V q = place.from({p.x, p.y}); points.emplace_back(q.x, q.y); }
                findObject(points, take);
            }, Cursor::Cross);
        };
        if (m_cm.rubber) {
            const auto& [a, z] = *m_cm.rubber;
            const Rect r{std::min(a.x, z.x), std::min(a.y, z.y), std::fabs(a.x - z.x), std::fabs(a.y - z.y)};
            m_c->strokeRoundRect(r, tool == "ellipse" ? std::min(r.w, r.h) / 2 : 0, 1.5f, ink);
        }
        if (m_cm.lassoLine.size() > 1) {
            auto l = m_cm.lassoLine;
            if (!m_cm.lasso) l = {l[0], {l[1].x, l[0].y}, l[1], {l[0].x, l[1].y}, l[0]};
            m_c->polyline(l, 3, under);
            m_c->polyline(l, 1.5f, m_cm.take ? ink : rgb(0xF05A5A));
        }
        if (!m_cm.path.empty()) {
            Outline o;
            for (const auto& k : m_cm.path) o.push_back({{k[0], k[1]}, {k[2], k[3]}, {k[4], k[5]}});
            std::vector<Canvas::Point> line{screen(o[0].at)};
            for (std::size_t i = 0; i + 1 < o.size(); ++i)
                for (int t = 1; t <= 16; ++t) line.push_back(screen(along(o[i], o[i + 1], t / 16.0)));
            if (m_mouse.x > pic.x && m_mouse.x < pic.right() && m_mouse.y > pic.y && m_mouse.y < pic.bottom() && !m_drag) line.push_back({m_mouse.x, m_mouse.y});
            m_c->polyline(line, 3, under);
            m_c->polyline(line, 1.5f, ink);
            for (std::size_t i = 0; i < o.size(); ++i) dot(screen(o[i].at), true, i == 0);
        }
    } else if (shown && drawnKind) {
        const auto shape = parseShape(m->at("shapeNow").asString());
        const auto drawn = lines(shape);
        for (const auto& l : drawn) {
            m_c->polyline(l, 3.5f, under);
            m_c->polyline(l, 1.5f, kind == "object" ? rgb(0xFFFFFF) : ink);
        }
        if (kind != "object" && !shape.empty() && shape[0].size() > 2) {
            const Outline& o = shape[0];
            V mid;
            for (const Knot& k : o) mid = mid + k.at * (1.0 / double(o.size()));
            const auto drag = [this, shape, place](const std::function<std::vector<Outline>(V from, V now, const Mouse&)>& to, Cursor cursor) {
                return [this, to, place, cursor](const Mouse& mm) {
                    startDrag([this, to, place, from = place.from({mm.x, mm.y})](const Mouse& now) { setMaskShape(shapeText(to(from, place.from({now.x, now.y}), now))); }, [this](const Mouse&) { edited(); }, cursor);
                };
            };
            // inside: it moves
            Rect box{1e9f, 1e9f, 0, 0};
            float x1 = -1e9f, y1 = -1e9f;
            for (const auto& p : drawn[0]) box.x = std::min(box.x, p.x), box.y = std::min(box.y, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
            box.w = x1 - box.x, box.h = y1 - box.y;
            hit(box, "cm:mask:move", Cursor::Move).down = drag([shape](V from, V now, const Mouse&) { return eachPoint(shape, [d = now - from](V p) { return p + d; }); }, Cursor::Move);
            // its softness: how far the outer line is
            const double feather = m->at("featherNow").asNumber(0);
            if (feather > 0) {
                const double wide = std::max(1e-6, length(o[1].at - mid)), k = 1 + feather / 2 / wide;
                auto outer = lines(eachPoint(shape, [mid, k](V p) { return mid + (p - mid) * k; }));
                for (const auto& l : outer)
                    for (std::size_t i = 0; i + 1 < l.size(); i += 2) m_c->polyline({l[i], l[i + 1]}, 1, faint(ink));
            }
            const V side = o[1].at - mid, beside = kind == "rectangle" || kind == "ellipse" ? (kind == "rectangle" ? (o[1].at + o[2].at) * 0.5 - mid : side) : side;
            const double reach = std::max(1e-6, length(beside));
            const V soft = mid + beside * (1 + (feather / 2 + 16 / place.scale()) / reach);
            m_c->polyline({screen(mid + beside), screen(soft)}, 1, faint(ink));
            dot(screen(soft), false, false);
            auto& fh = hit({screen(soft).x - 9, screen(soft).y - 9, 18, 18}, "cm:mask:feather", Cursor::Hand);
            fh.tip = shownText("Feather");
            fh.down = [this, place, feather, mid](const Mouse& mm) {
                startDrag([this, place, feather, mid, from = length(place.from({mm.x, mm.y}) - mid)](const Mouse& now) { setMaskValue("feather", std::max(0.0, feather + 2 * (length(place.from({now.x, now.y}) - mid) - from))); },
                          [this](const Mouse&) { edited(); }, Cursor::Hand);
            };
            // above it: it turns
            const V up = kind == "ellipse" ? o[0].at : kind == "rectangle" ? (o[0].at + o[1].at) * 0.5 : V{mid.x, place.from({0, box.y}).y};
            const V away = (up - mid) * (1 + 24 / place.scale() / std::max(1e-6, length(up - mid)));
            const V turn = mid + away;
            m_c->polyline({screen(up), screen(turn)}, 1, faint(ink));
            dot(screen(turn), false, true);
            auto& th = hit({screen(turn).x - 9, screen(turn).y - 9, 18, 18}, "cm:mask:turn", Cursor::Hand);
            th.tip = shownText("Turn; Shift keeps to 15 degrees");
            th.down = drag([shape, mid](V from, V now, const Mouse& mm) {
                double a = std::atan2(now.y - mid.y, now.x - mid.x) - std::atan2(from.y - mid.y, from.x - mid.x);
                if (mm.mods & ModShift) a = std::round(a / 0.2617993878) * 0.2617993878;
                const double cs = std::cos(a), sn = std::sin(a);
                return eachPoint(shape, [=](V p) { const V d = p - mid; return mid + V{cs * d.x - sn * d.y, sn * d.x + cs * d.y}; });
            }, Cursor::Hand);
            // its points
            for (std::size_t i = 0; i < o.size(); ++i) {
                const Canvas::Point p = screen(o[i].at);
                dot(p, true, false);
                const std::string id = "cm:mask:point" + std::to_string(i);
                auto& h = hit({p.x - 8, p.y - 8, 16, 16}, id, Cursor::Move);
                if (kind == "pen") {
                    const auto plain = drag([shape, i](V from, V now, const Mouse&) { auto s = shape; s[0][i].at = s[0][i].at + (now - from); return s; }, Cursor::Move);
                    h.down = [this, shape, i, plain](const Mouse& mm) {
                        if (!(mm.mods & ModCtrl)) return plain(mm);
                        auto s = shape;
                        if (s[0].size() < 4) return;
                        s[0].erase(s[0].begin() + std::ptrdiff_t(i));
                        setMaskShape(shapeText(s));
                        edited();
                    };
                    h.dbl = [this, shape, i](const Mouse&) {
                        auto s = shape;
                        Outline& line = s[0];
                        Knot& k = line[i];
                        if (length(k.in) + length(k.out) > 1e-6) k.in = k.out = {};
                        else {
                            const V a = line[(i + line.size() - 1) % line.size()].at, z = line[(i + 1) % line.size()].at, d = (z - a) * (1 / std::max(1e-6, length(z - a)));
                            k.in = d * (-length(k.at - a) / 3), k.out = d * (length(z - k.at) / 3);
                        }
                        setMaskShape(shapeText(s));
                        edited();
                    };
                    for (const auto& [handle, which] : {std::pair{o[i].in, 0}, std::pair{o[i].out, 1}}) {
                        if (length(handle) < 1e-6) continue;
                        const Canvas::Point q = screen(o[i].at + handle);
                        m_c->polyline({p, q}, 1, faint(ink));
                        dot(q, false, false);
                        hit({q.x - 7, q.y - 7, 14, 14}, id + (which ? "o" : "i"), Cursor::Move).down = drag([shape, i, which = which](V, V now, const Mouse& mm) {
                            auto s = shape;
                            Knot& k = s[0][i];
                            (which ? k.out : k.in) = now - k.at;
                            if (!(mm.mods & ModAlt)) {  // the other side stays in line
                                V& other = which ? k.in : k.out;
                                const V mine = which ? k.out : k.in;
                                other = mine * (-length(other) / std::max(1e-6, length(mine)));
                            }
                            return s;
                        }, Cursor::Move);
                    }
                } else {
                    const V far = o[(i + 2) % 4].at;
                    if (kind == "ellipse") h.down = drag([shape, i, far, mid](V, V now, const Mouse& mm) {
                        const V axis = shape[0][i].at - far, u = axis * (1 / std::max(1e-6, length(axis)));
                        const double k = std::max(0.02, ((now.x - far.x) * u.x + (now.y - far.y) * u.y) / std::max(1e-6, length(axis)));
                        if (mm.mods & ModShift) return eachPoint(shape, [=](V p) { return mid + (p - mid) * (2 * k - 1 > 0.02 ? 2 * k - 1 : 0.02); });
                        return eachPoint(shape, [=](V p) { const double d = (p.x - far.x) * u.x + (p.y - far.y) * u.y; return p + u * (d * (k - 1)); });
                    }, Cursor::Move);
                    else h.down = drag([shape, i, far](V, V now, const Mouse& mm) {
                        const V e1 = shape[0][(i + 1) % 4].at - far, e2 = shape[0][(i + 3) % 4].at - far, d = now - far;
                        const double det = e1.x * e2.y - e1.y * e2.x;
                        if (std::fabs(det) < 1e-6) return shape;
                        double p = std::max(0.02, (d.x * e2.y - d.y * e2.x) / det), q = std::max(0.02, (e1.x * d.y - e1.y * d.x) / det);
                        if (mm.mods & ModShift) p = q = std::max(p, q);
                        return eachPoint(shape, [=](V v) {
                            const V r = v - far;
                            const double s = (r.x * e2.y - r.y * e2.x) / det, t = (e1.x * r.y - e1.y * r.x) / det;
                            return far + e1 * (s * p) + e2 * (t * q);
                        });
                    }, Cursor::Move);
                }
            }
        }
    }
    clipHits(first, pic);
    m_c->popClip();

    // How the object tool works, over the picture's top edge
    if (m_cm.tool == "object") {
        const bool busy = m_colourWork && !m_colourWork->done;
        const float w = 154, x0 = std::round(pic.x + (pic.w - w) / 2), y0 = pic.y + 10;
        m_c->fillRoundRect({x0, y0, w, 32}, 8, rgba(0x1A1A1AE8));
        m_c->strokeRoundRect({x0, y0, w, 32}, 8, 1, rgba(0xFFFFFF22));
        struct Way { const char *id, *glyph, *tip; bool on; std::function<void()> act; };
        const Way ways[] = {{"lasso", "lasso", "Draw round it", m_cm.lasso, [this] { m_cm.lasso = true; }}, {"box", "rect", "A box round it", !m_cm.lasso, [this] { m_cm.lasso = false; }},
                            {"take", "plus", "Add to the object", m_cm.take, [this] { m_cm.take = true; }}, {"leave", "minus", "Take away from the object", !m_cm.take, [this] { m_cm.take = false; }}};
        float x = x0 + 6;
        for (const Way& y : ways) {
            const std::string id = std::string("cm:obj:") + y.id;
            const Rect r{x, y0 + 4, 24, 24};
            if (y.on || hot(id)) m_c->fillRoundRect(r, 4, y.on ? T(C::accentSoft) : rgba(0xFFFFFF1C));
            icon(y.glyph, {r.x + 4, r.y + 4, 16, 16}, y.on ? C::accent : rgb(0xE6E6E6));
            auto& h = hit(r, id, Cursor::Hand);
            h.tip = shownText(y.tip);
            h.down = [act = y.act](const Mouse&) { act(); };
            x += std::string_view(y.id) == "box" ? 34.f : 27.f;
        }
        icon(busy ? "clock" : "close", {x + 5, y0 + 9, 14, 14}, rgb(0xE6E6E6));
        auto& h = hit({x, y0 + 4, 24, 24}, "cm:obj:done", Cursor::Hand);
        h.tip = shownText(busy ? "Finding the object…" : "Done");
        h.down = [this](const Mouse&) { m_cm.tool = "select"; };
    }
}

void Editor::closePath() {
    if (m_cm.path.size() < 3) return;
    Outline o;
    for (const auto& k : m_cm.path) o.push_back({{k[0], k[1]}, {k[2], k[3]}, {k[4], k[5]}});
    m_cm.path.clear();
    m_cm.tool = "select";
    addMask("pen", shapeText({o}), {});
}

bool Editor::colourKey(int vk) {
    if (vk == KeyEscape) {
        if (!m_cm.path.empty()) { m_cm.path.clear(); m_host.invalidate(); return true; }
        if (m_cm.tool != "select") { m_cm.tool = "select"; m_host.invalidate(); return true; }
    }
    if (vk == KeyEnter && m_cm.tool == "pen" && m_cm.path.size() > 2) { closePath(); return true; }
    if (vk == KeyDelete && (colourMode() || m_cm.any) && m_cm.mask && m_cm.direct && (m_focus == "program" || m_focus == "color_controls" || m_focus == "properties")) { removeMask(m_cm.mask); return true; }
    return false;
}

void Editor::removeMask(qd_id id) {
    beginStep();
    putMasks([&](Json::Array& list) { std::erase_if(list, [&](const Json& m) { return idOf(m.at("id")) == id; }); });
    endStep();
    if (m_cm.mask == id) m_cm.mask = 0;
    if (const Json* e = colourEffect(); e && e->at("type").asString() == kOpacityMask && !e->contains("masks")) {  // the last of the opacity's: what held them goes too
        qd_clip_effect_edit(m_project, m_seq, m_cm.clip, m_cm.effect, "remove", 0);
        m_cm.effect = 0;
    }
    edited();
}

// The masks of an effect, one under the other: the open one with its numbers. In Color they stand under an adjustment,
// in Effect Controls under any effect. Returns where the next row goes.
float Editor::paintMaskList(const Json& effect, qd_id fx, float labelX, float right, float y) {
    const std::size_t first = m_nextHits.size();
    const auto tool = [&](const std::string& id, const char* glyph, float x, float cy, const char* tip, bool can, bool lit, const std::function<void()>& act) {
        const Rect r{x, cy - 11, 22, 22};
        if (lit || (can && hot(id))) m_c->fillRoundRect(r, 4, T(lit ? C::accentSoft : C::control));
        icon(glyph, {r.x + 4, r.y + 4, 14, 14}, lit ? C::accent : can ? C::textMuted : C::textOff);
        auto& h = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
        h.tip = shownText(tip);
        if (can) h.down = [act](const Mouse&) { act(); };
    };
    if (effect.contains("masks"))
        for (const auto& mk : effect.at("masks").asArray()) {
            const qd_id mid = idOf(mk.at("id"));
            const std::string kind = mk.at("kind").asString(), mn = std::to_string(mid);
            const bool open = mid == m_cm.mask && fx == m_cm.effect, lit = mk.at("enabled").asBool(true);
            const float boxTop = y;
            chevron("cp:mask" + mn, open, {labelX, y + 8, 10, 10}, C::textMuted);
            icon(kindIcon(kind), {labelX + 15, y + 6, 14, 14}, lit ? C::textMuted : C::textOff);
            text(mk.at("name").asString(), {labelX + 35, y + 6, right - labelX - 90, 14}, 12, lit ? C::text : C::textOff, open ? 600 : 400);
            auto& oh = hit({labelX - 4, y, right - labelX - 46, 26}, "cp:m" + mn, Cursor::Hand);
            oh.down = [this, mid, open](const Mouse&) { m_cm.mask = open ? 0 : mid; m_cm.direct = true; m_focus = "properties"; };
            oh.right = [this, mid](const Mouse& m) { maskMenu(mid, m.x, m.y); };
            oh.dbl = [this, mid, old = mk.at("name").asString()](const Mouse&) {
                m_cm.mask = mid;
                askText("Rename", old, [this](const std::string& t) { changeMask("name", t); edited(); });
            };
            tool("cp:meye" + mn, lit ? "eye" : "eye-off", right - 48, y + 13, "Use this mask", true, false, [this, mid, lit] { m_cm.mask = mid; changeMask("enabled", !lit); edited(); });
            tool("cp:mbin" + mn, "trash", right - 24, y + 13, "Delete the mask", true, false, [this, mid] { removeMask(mid); });
            y += 28;
            if (!open) continue;
            const float valX = labelX + 104;
            const auto plain = [&](const char* label, const char* what, const char* now, double lo, double hi, double per, const char* unit) {
                const double v = mk.at(now).asNumber(0);
                text(label, {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
                valueCell(std::string("cp:mv:") + what, valX, y + 12, v, unit, lo, hi, per, true, [this, what](double x) { setMaskValue(what, x); });
                const bool keyed = mk.at(what).contains("keys");
                diamondAt(std::string("cp:mk:") + what, right - 7, y + 12, keyed, keyed, [this, what, v, keyed] {
                    qd_mask_set_value(m_project, m_seq, m_cm.clip, m_cm.effect, m_cm.mask, what, v, keyed ? -1 : maskClock());
                    colourChanged();
                    edited();
                });
                y += 25;
            };
            if (mk.contains("shapeNow")) {
                const bool busy = m_colourWork && m_colourWork->tracking && !m_colourWork->done;
                text("Tracker", {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
                if (busy) {
                    const float w = std::max(30.f, right - valX - 30);
                    m_c->fillRoundRect({valX, y + 10, w, 4}, 2, T(C::sliderTrack));
                    m_c->fillRoundRect({valX, y + 10, std::max(4.f, w * float(m_colourWork->progress.load())), 4}, 2, T(C::accent));
                    tool("cp:trk:stop", "close", right - 24, y + 12, "Stop here", true, false, [this] { m_colourWork->stop = true; });
                } else {
                    float tx = valX - 4;
                    for (const auto& [glyph, way, tip] : {std::tuple{"go-in", -2, "Track back to the clip's start"}, std::tuple{"step-back", -1, "Track one frame back"}, std::tuple{"play-around", 0, "Track both ways"},
                                                          std::tuple{"step-fwd", 1, "Track one frame on"}, std::tuple{"go-out", 2, "Track on to the clip's end"}}) {
                        tool(std::string("cp:trk:") + glyph, glyph, tx, y + 12, tip, true, false, [this, way = way] { trackMask(way); });
                        tx += 23;
                    }
                    tool("cp:trk:how", "wrench2", tx + 2, y + 12, "How it is tracked", true, false, [this, tx, my = y + 24] {
                        const bool better = prefBool("Mask Tracking", "Better Quality", true), only = prefBool("Mask Tracking", "Position Only", false);
                        std::vector<MenuItem> items(5);
                        items[0].label = "Faster", items[0].checked = !better;
                        items[1].label = "Better Quality", items[1].checked = better;
                        items[2].separator = true;
                        items[3].label = "Position", items[3].checked = only;
                        items[4].label = "Position, Scale and Rotation", items[4].checked = !only;
                        const std::string got = menu(items, tx, my);
                        if (got == items[0].label || got == items[1].label) m_prefs[prefKey("Mask Tracking", "Better Quality")] = got == items[1].label;
                        if (got == items[3].label || got == items[4].label) m_prefs[prefKey("Mask Tracking", "Position Only")] = got == items[3].label;
                        savePrefs();
                    });
                }
                y += 27;
                const auto& keys = mk.at("shape");
                const std::size_t count = keys.contains("keys") ? keys.at("keys").asArray().size() : 0;
                text("Path", {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
                text(count ? std::to_string(count) + " " + shownText("keyframes") : shownText("Still"), {valX, y + 5, right - valX - 20, 14}, 12, C::textMuted);
                diamondAt("cp:path", right - 7, y + 12, count > 0, count > 0, [this, count, now = mk.at("shapeNow").asString()] {
                    qd_mask_set_shape(m_project, m_seq, m_cm.clip, m_cm.effect, m_cm.mask, now.c_str(), count ? -1 : maskClock());
                    colourChanged();
                    edited();
                });
                y += 25;
                plain("Feather", "feather", "featherNow", 0, 2000, 0.5, "px");
                plain("Opacity", "opacity", "opacityNow", 0, 100, 0.4, "%");
                plain("Expansion", "expansion", "expansionNow", -1000, 1000, 0.5, "px");
                if (kind == "object") {  // the edge of what was found: as it is, or made harder
                    const Json edge = mk.at("edge");
                    const std::string method = edge.isObject() ? edge.at("method").asString() : "";
                    int now = method == "scurve" ? 1 : method == "levels" ? 2 : 0;
                    const auto set = [this, edge](const char* what, const Json& to) {
                        Json e = edge.isObject() ? edge : Json::object();
                        e[what] = to;
                        changeMask("edge", e);
                    };
                    text("Sharpness", {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
                    choiceField("cp:edge", {valX - 4, y, std::max(60.f, right - valX - 16), 24}, {"Smooth", "S-Curve", "Levels"}, now, [this, set](int i) {
                        set("method", Json(std::string(i == 1 ? "scurve" : i == 2 ? "levels" : "smooth")));
                        edited();
                    });
                    y += 28;
                    const auto row = [&](const char* label, const char* what, double rest, double lo, double hi, double per, const char* unit) {
                        text(label, {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
                        m_fineValue = hi - lo < 12;
                        valueCell(std::string("cp:edge:") + what, valX, y + 12, edge.at(what).asNumber(rest), unit, lo, hi, per, true, [set, what](double x) { set(what, Json(x)); });
                        m_fineValue = false;
                        y += 25;
                    };
                    if (now == 1) row("Contrast", "contrast", 50, 0, 100, 0.4, "%"), row("Midpoint", "middle", 50, 1, 99, 0.4, "%");
                    if (now == 2) row("Input Black", "black", 0, 0, 100, 0.4, "%"), row("Input White", "white", 100, 0, 100, 0.4, "%"), row("Gamma", "gamma", 1, 0.1, 10, 0.02, "");
                }
            } else {
                const Json k = mk.at("key");
                const auto num = [&](const char* q) { return k.at(q).asNumber(0); };
                if (kind == "hsl") {
                    for (const auto& [label, what] : {std::pair{"Set Color", "cm-key-set"}, std::pair{"Add Color", "cm-key-add"}, std::pair{"Remove Color", "cm-key-remove"}}) {
                        text(label, {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
                        tool(std::string("cp:pick:") + what, "dropper", valX - 4, y + 12, label, true, m_pick == what, [this, what = what] { pickColour(what); });
                        y += 24;
                    }
                    const float sw = std::min(24.f, (right - labelX - 15) / 7);
                    for (int i = 0; i < 7; ++i) {
                        const Rect r{labelX + 15 + float(i) * sw, y + 2, sw, 22};
                        m_c->fillRoundRect({r.x + sw / 2 - 5, r.y + 6, 10, 10}, 5, i < 6 ? hueColour(i / 6.0, 0.75, 0.9) : rgb(0xD8D8D8));
                        hit(r, "cp:hue" + std::to_string(i), Cursor::Hand).down = [this, i](const Mouse&) {
                            beginStep();
                            if (i < 6) setMaskKey({{"hue", i * 60.0}, {"hueRange", 22}, {"hueSoft", 12}, {"satLow", 14}, {"satHigh", 100}, {"lumaLow", 4}, {"lumaHigh", 100}});
                            else setMaskKey({{"hueRange", 180}, {"satLow", 0}, {"satHigh", 14}, {"lumaLow", 4}, {"lumaHigh", 100}});
                            endStep();
                            edited();
                        };
                    }
                    y += 30;
                    const double hue = num("hue") / 360, half = num("hueRange") / 360;
                    const bool every = half >= 0.499;
                    const double shift = every ? 0 : hue - 0.5;
                    rangeStrip("cp:h", "H", {labelX + 15, y, right - labelX - 15, 30}, every ? 0 : 0.5 - half, every ? 1 : 0.5 + half, num("hueSoft") / 360, [shift](double t) { return hueColour(t + shift, 0.85, 0.9); }, [this, shift](double lo, double hi, double soft) {
                        const double h = (lo + hi) / 2 + shift;
                        setMaskKey({{"hue", (h - std::floor(h)) * 360}, {"hueRange", (hi - lo) * 180}, {"hueSoft", std::min(soft, 0.25) * 360}});
                    });
                    y += 32;
                    rangeStrip("cp:s", "S", {labelX + 15, y, right - labelX - 15, 30}, num("satLow") / 100, num("satHigh") / 100, num("satSoft") / 100, [hue, every](double t) { return hueColour(every ? 0.5 : hue, t, 0.85); },
                               [this](double lo, double hi, double soft) { setMaskKey({{"satLow", lo * 100}, {"satHigh", hi * 100}, {"satSoft", soft * 100}}); });
                    y += 32;
                }
                rangeStrip("cp:l", "L", {labelX + 15, y, right - labelX - 15, 30}, num("lumaLow") / 100, num("lumaHigh") / 100, num("lumaSoft") / 100, [](double t) { return hueColour(0, 0, t); },
                           [this](double lo, double hi, double soft) { setMaskKey({{"lumaLow", lo * 100}, {"lumaHigh", hi * 100}, {"lumaSoft", soft * 100}}); });
                y += 36;
                plain("Opacity", "opacity", "opacityNow", 0, 100, 0.4, "%");
                for (const auto& [label, key, hi, per, unit] : {std::tuple{"Soften", "blur", 200.0, 0.2, "px"}, std::tuple{"Clean Black", "cleanBlack", 100.0, 0.3, "%"}, std::tuple{"Clean White", "cleanWhite", 100.0, 0.3, "%"}}) {
                    text(label, {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
                    valueCell(std::string("cp:key:") + key, valX, y + 12, num(key), unit, 0, hi, per, true, [this, key = key](double v) { setMaskKey({{key, v}}); });
                    y += 25;
                }
            }
            text("Blend Mode", {labelX + 15, y + 5, 86, 14}, 12, C::textMuted);
            static const std::array<const char*, 3> blends{"add", "subtract", "intersect"};
            const std::string blend = mk.at("blend").asString();
            int which = int(std::find_if(blends.begin(), blends.end(), [&](const char* s) { return blend == s; }) - blends.begin()) % 3;
            choiceField("cp:blend", {valX, y, std::min(110.f, right - valX), S::control}, {"Add", "Subtract", "Intersect"}, which, [this](int i) { changeMask("blend", blends[std::size_t(i)]); edited(); });
            y += 30;
            bool inverted = mk.at("inverted").asBool(false);
            checkBox("cp:invert", labelX + 15, y + 4, inverted, "Inverted", true, [this](bool v) { changeMask("inverted", v); edited(); });
            y += 28;
            m_c->strokeRoundRect({labelX - 5, boxTop - 1, right - labelX + 9, y - boxTop}, 4, 1, T(C::fieldRing));
            y += 8;
        }
    if (fx != m_cm.effect)  // what is pressed among them makes this the effect that is worked on
        for (std::size_t i = first; i < m_nextHits.size(); ++i)
            for (auto* act : {&m_nextHits[i].down, &m_nextHits[i].dbl, &m_nextHits[i].right})
                if (*act) *act = [this, fx, run = std::move(*act)](const Mouse& m) { workOnMasks(fx); run(m); };
    return y;
}

// The masks of any effect of the chosen clip, not a grade's alone.
void Editor::workOnMasks(qd_id fx) {
    m_cm.sequence = false;
    m_cm.any = true;
    if (const qd_id clip = colourClip(); clip != m_cm.clip) m_cm.clip = clip, m_cm.suggested.clear();
    m_cm.effect = fx;
    m_cm.mask = 0;
    m_cm.direct = true;
    readColour(true);
}

// The buttons that make one, for a row of Effect Controls.
void Editor::paintMaskTools(qd_id fx, float x, float cy) {
    for (const char* k : {"ellipse", "rectangle", "pen", "object", "hsl", "luma"}) {
        const std::string id = "ec:mask:" + std::to_string(fx) + ":" + k;
        const Rect r{x, cy - 11, 22, 22};
        const bool on = m_cm.any && m_cm.effect == fx && m_cm.tool == k;
        if (on) m_c->fillRoundRect(r, 4, T(C::accentSoft));
        else hoverGround(id, r, 4, C::hoverFill);
        icon(kindIcon(k), {r.x + 4, r.y + 4, 14, 14}, on ? C::accent : C::textMuted);
        auto& h = hit(r, id, Cursor::Hand);
        h.tip = shownText(std::string("Create ") + kindName(k));
        h.down = [this, fx, k, on](const Mouse&) {
            qd_id of = fx;
            if (!of) {  // the clip's own opacity: what holds its masks is made with the first
                for (const auto& e : m_clipInfo.at("effects").asArray())
                    if (e.at("type").asString() == kOpacityMask) of = idOf(e.at("id"));
                if (!of) of = qd_effect_add(m_project, m_seq, idOf(m_clipInfo.at("id")), kOpacityMask), edited();
                if (!of) return say(std::string(qd_last_error()));
            }
            workOnMasks(of);
            m_cm.tool = on ? "select" : k;
            if (!on) m_cm.maskTool = k;
        };
        x += 24;
    }
}

void Editor::maskMenu(qd_id id, float x, float y) {
    m_cm.mask = id;
    const Json* m = colourMask();
    if (!m) return;
    const Json now = *m;
    const auto item = [](const char* label, bool can = true, bool on = false) {
        MenuItem it;
        it.label = label, it.enabled = can, it.checked = on;
        return it;
    };
    MenuItem line, over = item("Mask Overlay");
    line.separator = true;
    over.submenu = true;
    const std::string shownAs = prefString("Masks", "Overlay", "None");
    for (const char* c : {"None", "Red", "Green", "Blue"}) over.items.push_back(item(c, true, shownAs == c)), over.items.back().command = std::string("over:") + c;
    const std::string got = menu({item("Rename"), item("Duplicate"), line, item("Cut"), item("Copy"), item("Paste", !m_maskKept.empty()), item("Clear"), line, item("Inverted", true, now.at("inverted").asBool(false)), over}, x, y);
    const auto put = [this](const Json& like) {
        Json one = Json::object();
        for (const auto& [k, v] : like.asObject())
            if (k != "id") one[k] = v;  // it gets one of its own
        beginStep();
        putMasks([&](Json::Array& list) { list.push_back(one); });
        endStep();
        edited();
    };
    if (got == "Rename") askText("Rename", now.at("name").asString(), [this](const std::string& t) { changeMask("name", t); edited(); });
    else if (got == "Duplicate") put(now);
    else if (got == "Copy" || got == "Cut") {
        m_maskKept = now.dump(0);
        if (got == "Cut") removeMask(id);
    } else if (got == "Paste") {
        if (auto j = Json::parse(m_maskKept)) put(j.value());
    } else if (got == "Clear") removeMask(id);
    else if (got == "Inverted") changeMask("inverted", !now.at("inverted").asBool(false)), edited();
    else if (got.starts_with("over:")) {
        m_prefs[prefKey("Masks", "Overlay")] = got.substr(5);
        savePrefs();
        m_cm.viewKey.clear();
    }
    m_host.invalidate();
}

// ---------------------------------------------------------------- the grade's numbers
void Editor::paintColourProperties(const Rect& b) {
    if (!m_cm.info.isObject()) {
        text("Move the playhead over a clip to grade it", {b.x + 8, b.y + 60, b.w - 16, 16}, 12, C::textOff, 400, 1);
        return;
    }
    const std::size_t firstHit = m_nextHits.size();
    hit(b, "cp:body");
    m_c->pushClip(b);
    m_cm.propScroll = std::clamp(m_cm.propScroll, 0.f, std::max(0.f, m_cm.propLength - b.h));
    const float left = b.x + S::stripInset, right = b.right() - 16, top = b.y - m_cm.propScroll;
    float y = top + 6;
    const auto toggle = [&](const std::string& id, float x, float cy, bool on, bool can, const std::function<void()>& act, const char* tip) {
        const Rect r{x, cy - 7, 26, 14};
        m_c->fillRoundRect(r, 7, T(on && can ? C::accent : C::sliderTrack));
        m_c->fillRoundRect({on ? r.right() - 12 : r.x + 2, r.y + 2, 10, 10}, 5, T(on && can ? C::onAccent : C::text));
        auto& h = hit({r.x - 4, cy - 11, 34, 22}, id, can ? Cursor::Hand : Cursor::Arrow);
        h.tip = shownText(tip);
        if (can) h.down = [act](const Mouse&) { act(); };
    };
    const auto tool = [&](const std::string& id, const char* glyph, float x, float cy, const char* tip, bool can, bool lit, const std::function<void()>& act) {
        const Rect r{x, cy - 11, 22, 22};
        if (lit || (can && hot(id))) m_c->fillRoundRect(r, 4, T(lit ? C::accentSoft : C::control));
        icon(glyph, {r.x + 4, r.y + 4, 14, 14}, lit ? C::accent : can ? C::textMuted : C::textOff);
        auto& h = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
        h.tip = shownText(tip);
        if (can) h.down = [act](const Mouse&) { act(); };
    };
    const float labelX = left + 16, valueX = right - 62, trackX = std::min(labelX + 92, valueX - 60);
    // A row of an effect's number: its name, a line with a ring, the number, and a diamond.
    const auto number = [&](const char* label, const std::string& key, double lo, double hi, double rest, double shownAs, const char* unit) {
        const double v = colourValue(key, rest), k = std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
        const float cy = y + 12, x1 = valueX - 14, kx = trackX + float(k) * (x1 - trackX);
        const std::string id = "cp:" + key;
        text(label, {labelX, cy - 7, trackX - labelX - 6, 14}, 12, v != rest ? C::text : C::textMuted);
        sliderMark(id, trackX, x1, cy, k);
        auto& h = hit({trackX - 8, cy - 11, x1 - trackX + 16, 22}, id, Cursor::SizeWE);
        h.down = [this, key, lo, hi, trackX, x1, kx](const Mouse& m) {
            const auto at = [=](float x) { return lo + std::clamp(double(x - trackX) / double(x1 - trackX), 0.0, 1.0) * (hi - lo); };
            const float grab = std::fabs(m.x - kx) < 8 ? m.x - kx : 0;
            beginStep();
            if (grab == 0 && m.x != kx) setColour(key, at(m.x));
            startDrag([this, key, at, grab, x = m.x, last = m.x](const Mouse& mm) mutable {
                x += (mm.x - last) * (mm.mods & ModCtrl ? 0.1f : 1.f);
                last = mm.x;
                setColour(key, at(x - grab));
            }, [this](const Mouse&) { edited(); }, Cursor::SizeWE);
        };
        h.dbl = [this, key, rest](const Mouse&) { setColour(key, rest); edited(); };
        numberCell(id + ":n", valueX, cy, v * shownAs, unit, lo * shownAs, hi * shownAs, (hi - lo) * shownAs / 400, [this, key, shownAs](double x) { setColour(key, x / shownAs); });
        // the diamond
        const Json* e = colourEffect();
        std::vector<double> keys;
        if (e)
            for (const auto& p : e->at("params").asArray())
                if (p.at("key").asString() == key && p.at("keyframes").isArray())
                    for (const auto& t : p.at("keyframes").asArray()) keys.push_back(t.asNumber());
        const double now = maskClock(), near = 0.5 / std::max(1.0, m_fps);
        const bool on = std::any_of(keys.begin(), keys.end(), [&](double t) { return std::fabs(t - now) < near; });
        diamondAt(id + ":k", right - 7, cy, on, !keys.empty(), [this, key, v, on, now, one = keys.size() == 1] {
            const qd_id fx = colourAdjust();
            if (on && one) qd_clip_clear_keyframes(m_project, m_seq, m_cm.clip, fx, key.c_str());
            else if (on) qd_keyframe_remove(m_project, m_seq, m_cm.clip, fx, key.c_str(), now);
            else qd_effect_set(m_project, m_seq, m_cm.clip, fx, key.c_str(), &v, 1, now);
            colourChanged();
            edited();
        });
        y += 25;
    };
    const auto title = [&](const char* name, const char* silent) {
        const bool off = colourValue(std::string(silent) + "Off", 0) > 0.5;
        text(name, {labelX, y + 6, 160, 14}, 12, C::textStrong, 600);
        toggle(std::string("cp:sw:") + silent, right - 26, y + 13, !off, true, [this, silent, off] { setColour(std::string(silent) + "Off", off ? 0 : 1); edited(); }, "Show or hide this group");
        y += 27;
    };

    int index = 0;
    const Json info = m_cm.info;  // what is pressed below may read the clip again
    std::vector<const Json*> modes;
    for (const auto& e : info.at("effects").asArray())
        if (e.at("type").asString() == kMode) modes.push_back(&e);
    if (modes.empty()) {
        text(m_cm.sequence ? "The sequence has no grade yet" : "This clip has no grade yet", {left, y + 10, right - left, 14}, 12, C::textMuted);
        y += 34;
        const std::string label = shownText("Add Adjustment");
        const Rect r{left, y, measure(label, 12) + 24, S::control};
        m_c->fillRoundRect(r, 4, T(lit("cp:add", C::controlRaised, C::field)));
        m_c->strokeRoundRect(r, 4, 1, T(C::fieldRing));
        text(label, {r.x, r.y + 5, r.w, 14}, 12, C::text, 400, 1);
        hit(r, "cp:add", Cursor::Hand).down = [this](const Mouse&) { colourAdjust(); edited(); };
        y += 34;
    }
    for (const Json* e : modes) {
        const qd_id id = idOf(e->at("id"));
        const bool here = id == m_cm.effect, on = e->at("enabled").asBool();
        const std::string n = std::to_string(index++), name = e->contains("given") ? e->at("given").asString() : shownText("Adjust");
        if (here) m_c->fillRoundRect({left - 4, y, right - left + 8, 28}, 4, T(C::field));
        chevron("cp:adjust" + std::to_string(id), here, {left + 2, y + 9, 10, 10}, C::textMuted);
        text(name, {left + 18, y + 7, right - left - 118, 14}, 12, on ? C::textStrong : C::textOff, here ? 600 : 400);
        hit({left - 4, y, right - left - 78, 28}, "cp:open" + n, Cursor::Hand).down = [this, id](const Mouse&) { m_cm.effect = id; m_cm.mask = 0; readColour(); };
        tool("cp:mask" + n, "mask", right - 82, y + 14, "Masks: where in the picture it works", true, e->contains("masks"), [this, id, x = right - 82, my = y + 28] {
            m_cm.effect = id;
            readColour();
            std::vector<MenuItem> items;
            for (const char* k : {"object", "ellipse", "rectangle", "pen", "hsl", "luma"}) {
                MenuItem it;
                it.label = std::string(kindName(k)) + " Tool";
                it.command = k;
                items.push_back(std::move(it));
            }
            const std::string got = menu(items, x, my);
            for (const char* k : {"object", "ellipse", "rectangle", "pen", "hsl", "luma"})
                if (got == k) m_cm.tool = m_cm.maskTool = k, m_cm.direct = true;
        });
        tool("cp:reset" + n, "reset", right - 56, y + 14, "Put it back", true, false, [this, id] { qd_clip_effect_edit(m_project, m_seq, m_cm.clip, id, "reset", 0); colourChanged(); edited(); });
        toggle("cp:on" + n, right - 28, y + 14, on, true, [this, id, on] { qd_clip_effect_edit(m_project, m_seq, m_cm.clip, id, "enable", on ? 0 : 1); colourChanged(); edited(); }, on ? "Turn it off" : "Turn it on");
        y += 34;
        if (!here) continue;

        y = paintMaskList(*e, id, labelX, right, y);

        // ---- its numbers
        title("Luminance", "tone");
        number("Contrast", "contrast", 0, 3, 1, 1, "");
        number("Pivot", "pivot", -0.4, 0.4, 0, 1, "");
        number("Exposure", "exposure", -5, 5, 0, 1, "");
        number("Black", "black", -1, 1, 0, 1, "");
        text("Chroma", {labelX, y + 6, 160, 14}, 12, C::textStrong, 600);
        y += 27;
        number("Temperature", "temperature", -100, 100, 0, 1, "");
        number("Tint", "tint", -100, 100, 0, 1, "");
        number("Saturation", "saturation", 0, 3, 1, 1, "");
        title("Detail", "detail");
        number("Texture", "texture", -100, 100, 0, 1, "");
        number("Sharpness", "sharpness", -100, 100, 0, 1, "");
        y += 4;
        if (!colourMode()) {
            const std::string label = shownText("Color Controls");
            const Rect r{labelX, y, measure(label, 12) + 42, S::control};
            m_c->fillRoundRect(r, 4, T(lit("cp:go", C::controlRaised, C::field)));
            m_c->strokeRoundRect(r, 4, 1, T(C::fieldRing));
            icon("cm-contrast", {r.x + 8, r.y + 5, 14, 14}, C::textMuted);
            text(label, {r.x + 28, r.y + 5, r.w - 32, 14}, 12, C::text);
            auto& h = hit(r, "cp:go", Cursor::Hand);
            h.tip = shownText("Every control, at the picture");
            h.down = [this](const Mouse&) { switchWorkspace("Color"); };
            y += 34;
        }
        y += 6;
    }
    m_cm.propLength = y - top + 8;
    clipHits(firstHit, b);
    m_c->popClip();
    if (m_cm.propLength > b.h) {
        const float h = std::max(24.f, b.h * b.h / m_cm.propLength), room = b.h - h;
        const Rect knob{b.right() - 9, b.y + m_cm.propScroll / (m_cm.propLength - b.h) * room, 5, h};
        m_c->fillRoundRect(knob, 2.5f, T(lit("cp:scroll", C::textMuted, C::controlRaised)));
        hit({knob.x - 3, b.y, 11, b.h}, "cp:scroll").down = [this, room, all = m_cm.propLength - b.h](const Mouse& m) {
            startDrag([this, room, all, y0 = m.y, s0 = m_cm.propScroll](const Mouse& mm) { m_cm.propScroll = s0 + (mm.y - y0) / std::max(1.f, room) * all; }, nullptr, Cursor::Arrow);
        };
    }
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i)
        if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this](float notches, unsigned) { m_cm.propScroll = std::max(0.f, m_cm.propScroll - notches * 48); };
}

Color Editor::faint(Color c) const { return Color{(c.rgba & 0xFFFFFF00u) | 0x90u}; }

void Editor::diamondAt(const std::string& id, float cx, float cy, bool on, bool some, std::function<void()> act) {
    const std::vector<Canvas::Point> p{{cx, cy - 4.5f}, {cx + 4.5f, cy}, {cx, cy + 4.5f}, {cx - 4.5f, cy}, {cx, cy - 4.5f}};
    if (on) m_c->fillPolygon({p[0], p[1], p[2], p[3]}, T(C::accent));
    else m_c->polyline(p, 1.2f, T(some ? C::accent : lit(id, C::text, C::textOff)));
    auto& h = hit({cx - 9, cy - 10, 18, 20}, id, Cursor::Hand);
    h.tip = shownText(on ? "Remove the keyframe" : "Add a keyframe here");
    h.down = [act = std::move(act)](const Mouse&) { act(); };
}

// A number with two digits after the point where the range is small.
void Editor::numberCell(const std::string& id, float x, float cy, double v, const char* unit, double lo, double hi, double perPx, std::function<void(double)> set) {
    const bool fine = hi - lo < 12;
    m_fineValue = fine;
    valueCell(id, x, cy, fine ? std::round(v * 100) / 100 : std::round(v * 10) / 10, unit, lo, hi, perPx, true, std::move(set));
    m_fineValue = false;
}

// A range on a strip of what it ranges over: the upper marks hold its edges, the lower ones where it has faded out, and
// the middle carries it.
void Editor::rangeStrip(const std::string& id, const char* label, const Rect& r, double lo, double hi, double soft, const std::function<Color(double)>& paint, std::function<void(double, double, double)> put) {
    const float x0 = r.x + 18, x1 = r.right() - 6, cy = r.y + r.h / 2;
    text(label, {r.x, cy - 7, 16, 14}, 12, C::textMuted);
    for (float x = x0; x < x1; x += 2) m_c->fillRect({x, cy - 1.5f, std::min(2.f, x1 - x), 3}, paint((x - x0) / (x1 - x0)));
    const auto at = [&](double v) { return x0 + float(std::clamp(v, 0.0, 1.0)) * (x1 - x0); };
    const Color ink = T(C::text), dim = T(C::textMuted);
    m_c->fillPolygon({{at(lo - soft), cy - 2}, {at(lo), cy - 9}, {at(hi), cy - 9}, {at(hi + soft), cy - 2}}, faint(dim));
    for (const double v : {lo, hi}) m_c->fillPolygon({{at(v) - 4.5f, cy - 11}, {at(v) + 4.5f, cy - 11}, {at(v), cy - 4}}, ink);
    for (const double v : {lo - soft, hi + soft}) m_c->fillPolygon({{at(v) - 4.5f, cy + 10}, {at(v) + 4.5f, cy + 10}, {at(v), cy + 3}}, dim);
    hit({x0 - 6, cy - 13, x1 - x0 + 12, 26}, id, Cursor::SizeWE).down = [=, this](const Mouse& m) {
        const auto value = [=](float x) { return std::clamp(double(x - x0) / double(x1 - x0), 0.0, 1.0); };
        const auto near = [&](double v) { return std::fabs(m.x - (x0 + float(std::clamp(v, 0.0, 1.0)) * (x1 - x0))); };
        int what = 0;  // 1 low edge, 2 high edge, 3 softness, 0 the whole
        if (m.y > cy) what = std::min(near(lo - soft), near(hi + soft)) < 12 ? 3 : 0;
        else if (std::min(near(lo), near(hi)) < 9) what = near(lo) < near(hi) || (near(lo) == near(hi) && value(m.x) < lo) ? 1 : 2;
        const bool lowSide = near(lo - soft) < near(hi + soft);
        startDrag([=, from = value(m.x)](const Mouse& mm) {
            const double d = value(mm.x) - from;
            if (what == 1) put(std::clamp(lo + d, 0.0, hi), hi, soft);
            else if (what == 2) put(lo, std::clamp(hi + d, lo, 1.0), soft);
            else if (what == 3) put(lo, hi, std::clamp(soft + (lowSide ? -d : d), 0.0, 0.5));
            else {
                const double go = std::clamp(d, -lo, 1 - hi);
                put(lo + go, hi + go, soft);
            }
        }, [this](const Mouse&) { edited(); }, Cursor::SizeWE);
    };
}

}  // namespace fd
