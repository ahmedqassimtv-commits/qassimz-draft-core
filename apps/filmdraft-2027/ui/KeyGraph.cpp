// FilmDraft Pro 2027 - Effect Controls, under an animated setting that is opened: its value over the clip as it is played, how
// fast it changes under that, and on the value the handles that make a keyframe gentler or harder.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
bool sameKey(const auto& a, const auto& b) { return a.clip == b.clip && a.effect == b.effect && a.prop == b.prop && std::fabs(a.time - b.time) < 1e-5; }
}  // namespace

bool Editor::keyChosen(const KeyAt& at) const {
    return std::ranges::any_of(m_chosenKeys, [&](const KeyAt& k) { return sameKey(k, at); });
}

bool Editor::deleteKeyframe() {
    const std::vector<KeyAt> keys = std::exchange(m_chosenKeys, {});
    const Step one(*this);
    bool any = false;
    for (const KeyAt& at : keys)
        if (at.clip && m_selected.count(at.clip)) any |= qd_keyframe_remove(m_project, m_seq, at.clip, at.effect, at.prop.c_str(), at.time) == 1;
    if (any) edited();
    return any;
}

std::vector<double> Editor::keyTimes(const KeyAt& of) const {
    std::vector<double> out;
    if (const auto r = Json::parse(qd_clip_curve_json(m_project, m_seq, of.clip, of.effect, of.prop.c_str())); r && r.value().isArray())
        for (const Json& k : r.value().asArray()) out.push_back(k.at("time").asNumber());
    return out;
}

void Editor::pressKey(const KeyAt& at, const Mouse& m, double cStart, double cDur, double perPixel) {
    m_focus = "effect_controls";
    if (m.mods & (ModShift | ModCtrl)) {
        if (std::erase_if(m_chosenKeys, [&](const KeyAt& k) { return sameKey(k, at); })) return m_host.invalidate();
        m_chosenKeys.push_back(at);
    } else if (!keyChosen(at)) {
        m_chosenKeys = {at};
    }
    // How far they all may go: none passes a keyframe that stays, and none leaves the clip.
    double least = -1e9, most = 1e9;
    const double frame = 1 / std::max(1.0, m_fps);
    for (const KeyAt& k : m_chosenKeys) {
        const std::vector<double> times = keyTimes(k);
        least = std::max(least, -k.time), most = std::min(most, cDur - k.time);
        for (const double t : times) {
            if (keyChosen({k.clip, k.effect, k.prop, t})) continue;
            if (t < k.time) least = std::max(least, t + frame - k.time);
            else most = std::min(most, t - frame - k.time);
        }
    }
    least = std::min(least, 0.0), most = std::max(most, 0.0);
    startDrag([this, at, cStart, perPixel, least, most, x0 = m.x, from = m_chosenKeys](const Mouse& mm) {
        if (m_chosenKeys.size() != from.size()) return;
        const double now = [&] {
            for (std::size_t i = 0; i < from.size(); ++i)
                if (sameKey(from[i], at)) return m_chosenKeys[i].time - from[i].time;
            return 0.0;
        }();
        if (std::fabs(mm.x - x0) < 3 && now == 0) return;
        const double by = std::clamp(onFrame(cStart + at.time + double(mm.x - x0) * perPixel) - cStart - at.time, least, most);
        if (std::fabs(by - now) < 1e-6) return;
        // The one in front goes first, so that none steps on another of them.
        std::vector<std::size_t> order(from.size());
        std::iota(order.begin(), order.end(), std::size_t(0));
        std::ranges::sort(order, [&](std::size_t a, std::size_t b) { return by > now ? from[a].time > from[b].time : from[a].time < from[b].time; });
        for (const std::size_t i : order)
            if (qd_keyframe_move(m_project, m_seq, from[i].clip, from[i].effect, from[i].prop.c_str(), m_chosenKeys[i].time, from[i].time + by) == 1) m_chosenKeys[i].time = from[i].time + by;
        edited();
    }, [this, at, cStart, plain = !(m.mods & (ModShift | ModCtrl))](const Mouse&) {
        if (!keyChosen(at) || !plain) return;  // it was moved
        m_chosenKeys = {at};
        seek(cStart + at.time);
    }, Cursor::SizeWE);
}

// A frame pulled over the right column takes the keyframes in it.
void Editor::markKeys(const Mouse& m) {
    m_focus = "effect_controls";
    const std::vector<KeyAt> had = m.mods & (ModShift | ModCtrl) ? m_chosenKeys : std::vector<KeyAt>{};
    m_chosenKeys = had;
    startDrag([this, had, x0 = m.x, y0 = m.y](const Mouse& mm) {
        const Rect f{std::min(x0, mm.x), std::min(y0, mm.y), std::fabs(mm.x - x0), std::fabs(mm.y - y0)};
        if (!m_keyFrame && f.w + f.h < 4) return;
        m_keyFrame = f;
        m_chosenKeys = had;
        for (const KeySpot& s : m_keySpots)
            if (s.x >= f.x - 4 && s.x <= f.right() + 4 && s.y >= f.y - 4 && s.y <= f.bottom() + 4 && !keyChosen(s.at)) m_chosenKeys.push_back(s.at);
        m_host.invalidate();
    }, [this](const Mouse&) { m_keyFrame.reset(); m_host.invalidate(); }, Cursor::Arrow);
}

void Editor::chooseAllKeys() {
    m_chosenKeys.clear();
    for (const KeySpot& s : m_keySpots) m_chosenKeys.push_back(s.at);
    m_host.invalidate();
}

void Editor::copyKeys() {
    if (m_chosenKeys.empty()) return;
    m_keyCopies.clear();
    double first = 1e300;
    for (const KeyAt& k : m_chosenKeys) first = std::min(first, k.time);
    for (const KeyAt& k : m_chosenKeys) {
        const auto r = Json::parse(qd_clip_curve_json(m_project, m_seq, k.clip, k.effect, k.prop.c_str()));
        if (!r || !r.value().isArray()) continue;
        for (const Json& one : r.value().asArray()) {
            if (std::fabs(one.at("time").asNumber() - k.time) > 1e-5) continue;
            KeyCopy c{k, effectTypeOf(k.effect), k.time - first, int(one.at("kind").asNumber()), {}, {}};
            for (const Json& v : one.at("values").asArray()) c.values.push_back(v.asNumber());
            for (std::size_t i = 0; i < 4; ++i) c.ease[i] = one.at("ease").asArray()[i].asNumber();
            m_keyCopies.push_back(std::move(c));
        }
    }
}

// The type of an effect of the clip that is shown; empty for Motion, Opacity and Volume.
std::string Editor::effectTypeOf(qd_id effect) const {
    if (effect && m_clipInfo.at("effects").isArray())
        for (const Json& e : m_clipInfo.at("effects").asArray())
            if ((e.at("id").isString() ? std::strtoull(e.at("id").asString().c_str(), nullptr, 10) : qd_id(e.at("id").asNumber())) == effect) return e.at("type").asString();
    return {};
}

// At the playhead, on this clip or on another: on its own effect of the same kind.
void Editor::pasteKeys(qd_id clip, double at) {
    if (!clip || m_keyCopies.empty()) return;
    const Step one(*this);
    std::vector<KeyAt> made;
    for (const KeyCopy& c : m_keyCopies) {
        KeyAt k{clip, 0, c.from.prop, at + c.after};
        if (c.from.effect) {
            if (m_clipInfo.at("effects").isArray())
                for (const Json& e : m_clipInfo.at("effects").asArray()) {
                    const qd_id id = e.at("id").isString() ? std::strtoull(e.at("id").asString().c_str(), nullptr, 10) : qd_id(e.at("id").asNumber());
                    if (id == c.from.effect || (!k.effect && e.at("type").asString() == c.type)) k.effect = id;
                }
            if (!k.effect) continue;
        }
        int ok = 0;
        if (k.effect) ok = qd_effect_set(m_project, m_seq, clip, k.effect, k.prop.c_str(), c.values.data(), int(c.values.size()), k.time);
        else if (k.prop == "volume") ok = qd_clip_set_volume(m_project, m_seq, clip, c.values[0], k.time);
        else ok = qd_clip_set_motion(m_project, m_seq, clip, k.prop.c_str(), c.values[0], c.values.size() > 1 ? c.values[1] : 0, k.time, 0);
        if (ok != 1) continue;
        (void)qd_keyframe_set_kind(m_project, m_seq, clip, k.effect, k.prop.c_str(), k.time, c.kind);
        made.push_back(k);
    }
    for (std::size_t i = 0; i < made.size(); ++i)  // once they all stand: the way between two is told by both
        if (made.size() == m_keyCopies.size() && m_keyCopies[i].kind == 1) (void)qd_keyframe_ease(m_project, m_seq, clip, made[i].effect, made[i].prop.c_str(), made[i].time, m_keyCopies[i].ease.data());
    if (made.empty()) return say(shownText("This clip has nothing these keyframes belong to"));
    m_chosenKeys = std::move(made);
    edited();
}

void Editor::paintKeyGraph(const Rect& r, qd_id clip, qd_id fx, const std::string& prop, const std::function<float(double)>& xOf) {
    const auto parsed = Json::parse(qd_clip_curve_json(m_project, m_seq, clip, fx, prop.c_str()));
    if (!parsed || !parsed.value().isArray() || parsed.value().size() == 0 || r.w < 40) return;
    const auto& keys = parsed.value().asArray();
    const std::size_t parts = std::min<std::size_t>(3, keys[0].at("values").size());  // of a colour, without its alpha
    std::vector<std::vector<curve::Point>> lines(parts);
    double low = 1e300, high = -1e300;
    for (const Json& k : keys)
        for (std::size_t i = 0; i < parts; ++i) {
            curve::Point p{};
            p.time = k.at("time").asNumber(), p.value = k.at("values").asArray()[i].asNumber(), p.kind = int(k.at("kind").asNumber());
            const auto& e = k.at("ease").asArray();
            p.x1 = e[0].asNumber(), p.y1 = e[1].asNumber(), p.x2 = e[2].asNumber(), p.y2 = e[3].asNumber();
            lines[i].push_back(p);
        }
    const Rect value{r.x, r.y, r.w, std::floor(r.h * 0.6f)}, speed{r.x, value.bottom() + 4, r.w, r.h - value.h - 4};
    const double t0 = lines[0].front().time, t1 = lines[0].back().time, perPixel = (t1 - t0) / std::max(1.0, double(xOf(t1) - xOf(t0)));
    const float left = std::max(r.x, xOf(t0)), right = std::min(r.right(), xOf(t1));
    const auto timeAt = [&](float x) { return t0 + double(x - xOf(t0)) * perPixel; };
    std::vector<std::vector<double>> seen(parts);
    std::vector<float> xs;
    for (float x = left; x <= right; x += 1.5f) xs.push_back(x);
    for (std::size_t i = 0; i < parts; ++i) {
        for (const float x : xs) seen[i].push_back(curve::valueAt(lines[i], timeAt(x), 0));
        for (const auto& p : lines[i]) low = std::min(low, p.value), high = std::max(high, p.value);
        for (const double v : seen[i]) low = std::min(low, v), high = std::max(high, v);
    }
    const double room = high - low > 1e-9 ? high - low : 1;
    if (high - low <= 1e-9) low -= 0.5;
    const auto yOf = [&](double v) { return value.y + 8 + float((1 - (v - low) / room) * double(value.h - 16)); };
    static const std::uint32_t kInk[]{0xF0A44C, 0x6EA6E8, 0x7CCB8C};
    m_c->pushClip(r);
    for (const Rect& g : {value, speed}) {
        m_c->fillRect(g, T(C::bar));
        m_c->fillRect({g.x, g.bottom() - 1, g.w, 1}, T(C::barBorder));
    }
    double fastest = 1e-9;
    std::vector<double> rates(xs.size(), 0);
    for (std::size_t n = 1; n < xs.size(); ++n) {
        double all = 0;
        for (std::size_t i = 0; i < parts; ++i) all += (seen[i][n] - seen[i][n - 1]) * (seen[i][n] - seen[i][n - 1]);
        rates[n] = (parts == 1 ? seen[0][n] - seen[0][n - 1] : std::sqrt(all)) / std::max(1e-9, 1.5 * perPixel);
        fastest = std::max(fastest, std::fabs(rates[n]));
    }
    if (rates.size() > 1) rates[0] = rates[1];
    std::vector<Canvas::Point> path;
    for (std::size_t n = 0; n < xs.size(); ++n) path.push_back({xs[n], speed.y + speed.h / 2 - float(rates[n] / fastest) * (speed.h / 2 - 5)});
    m_c->fillRect({speed.x, std::round(speed.y + speed.h / 2), speed.w, 1}, T(C::barBorder));
    if (path.size() > 1) m_c->polyline(path, 1.5f, T(C::textMuted));
    for (std::size_t i = 0; i < parts; ++i) {
        path.clear();
        for (std::size_t n = 0; n < xs.size(); ++n) path.push_back({xs[n], yOf(seen[i][n])});
        if (path.size() > 1) m_c->polyline(path, 1.5f, rgb(kInk[i]));
        for (const auto& p : lines[i]) m_c->fillRoundRect({xOf(p.time) - 2.5f, yOf(p.value) - 2.5f, 5, 5}, 1, rgb(0xDBDBDB));
    }
    // The handles, on the part that changes most: of a place both halves go the same way.
    std::size_t most = 0;
    const auto span = [&](std::size_t i) { return std::ranges::max(lines[i], {}, &curve::Point::value).value - std::ranges::min(lines[i], {}, &curve::Point::value).value; };
    for (std::size_t i = 1; i < parts; ++i)
        if (span(i) > span(most)) most = i;
    const auto& line = lines[most];
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const curve::Point a = line[i], b = line[i + 1];
        if (a.kind == curve::Linear || a.kind == curve::Hold) continue;
        const double dt = b.time - a.time, dv = b.value - a.value;
        for (const bool out : {true, false}) {
            const double hx = out ? a.x1 : a.x2, hy = out ? a.y1 : a.y2;
            const float x = xOf(a.time + hx * dt), y = std::clamp(yOf(a.value + hy * dv), value.y + 4, value.bottom() - 4), kx = xOf(out ? a.time : b.time), ky = yOf(out ? a.value : b.value);
            const std::string id = "ec:handle:" + std::to_string(fx) + prop + std::to_string(i) + (out ? "o" : "i");
            const Color blue = hot(id) ? T(C::accent) : rgb(0x5AA9FF);
            m_c->polyline({{kx, ky}, {x, y}}, 1, blue);
            m_c->fillRoundRect({x - 3.5f, y - 3.5f, 7, 7}, 3.5f, blue);
            if (x < r.x || x > r.right()) continue;
            hit({x - 7, y - 7, 14, 14}, id, Cursor::Move).down = [this, clip, fx, prop, a, out, dt, dv, room, h = value.h, perPixel](const Mouse& m) {
                startDrag([this, clip, fx, prop, a, out, dt, dv, room, h, perPixel, mx = m.x, my = m.y](const Mouse& mm) {
                    double ease[4]{a.x1, a.y1, a.x2, a.y2};
                    ease[out ? 0 : 2] = std::clamp(ease[out ? 0 : 2] + double(mm.x - mx) * perPixel / dt, 0.0, 1.0);
                    if (std::fabs(dv) > 1e-9 && !(mm.mods & ModShift)) ease[out ? 1 : 3] -= double(mm.y - my) / double(h - 16) * room / dv;
                    if (qd_keyframe_ease(m_project, m_seq, clip, fx, prop.c_str(), a.time, ease) == 1) edited();
                }, nullptr, Cursor::Move);
            };
        }
    }
    char s[32];
    for (const auto& [v, y] : {std::pair{high, value.y + 1}, std::pair{low, value.bottom() - 13}}) {
        std::snprintf(s, sizeof s, "%.5g", v);
        text(s, {r.right() - 64, y, 60, 11}, 9.5f, C::textFaint, 400, 2, true);
    }
    m_c->popClip();
}

}  // namespace fd
