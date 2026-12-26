// FilmDraft Pro 2027 - Effect Controls, under an animated setting that is opened: its value over the clip as it is played, how
// fast it changes under that, and on the value the handles that make a keyframe gentler or harder.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;

bool Editor::deleteKeyframe() {
    const KeyAt at = m_kfAt;
    m_kfAt = {};
    m_kfSelected.clear();
    if (!at.clip || at.prop.empty() || !m_selected.count(at.clip)) return false;
    if (qd_keyframe_remove(m_project, m_seq, at.clip, at.effect, at.prop.c_str(), at.time) != 1) return false;
    edited();
    return true;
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
