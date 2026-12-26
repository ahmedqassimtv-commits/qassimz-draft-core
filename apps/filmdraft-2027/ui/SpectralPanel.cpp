// Spectral Repair: a clip's sound by time and pitch, and the sounds taken out of it by the place they fill. A place is drawn
// with a drag, moved and pulled by its edges, and heard at once; the file stays as it is.
#include <algorithm>
#include <cmath>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp

namespace {
// The pitches as qd_sound_spectrogram spaces them: 0 the lowest .. 1 the highest.
constexpr double kLowest = 40, kSpan = 500;
double pitchAt(double up) { return kLowest * std::pow(kSpan, std::clamp(up, 0.0, 1.0)); }
double upOf(double hz) { return std::log(std::max(hz, 1.0) / kLowest) / std::log(kSpan); }

// Quiet to loud: the ground, the deep of the accent, the accent, white.
std::array<std::uint8_t, 3> heat(double v) {
    static constexpr double kAt[] = {0, 0.35, 0.7, 1};
    static constexpr double kInk[][3] = {{12, 12, 14}, {84, 34, 52}, {240, 150, 40}, {255, 248, 226}};
    std::size_t i = 0;
    while (i < 2 && v > kAt[i + 1]) ++i;
    const double k = std::clamp((v - kAt[i]) / (kAt[i + 1] - kAt[i]), 0.0, 1.0);
    std::array<std::uint8_t, 3> out{};
    for (std::size_t c = 0; c < 3; ++c) out[c] = std::uint8_t(std::lround(kInk[i][c] + (kInk[i + 1][c] - kInk[i][c]) * k));
    return out;
}

std::string placesText(const std::vector<std::array<double, 5>>& places) {
    Json all = Json::array();
    for (const auto& p : places) {
        Json one = Json::array();
        for (const double v : p) one.push(v);
        all.push(std::move(one));
    }
    return all.dump();
}
}  // namespace

const Editor::ClipView* Editor::spectralClip() const {
    const ClipView* found = nullptr;
    for (const auto& c : m_clips) {
        if (c.kind != "media" || c.media.empty() || c.track >= m_tracks.size() || m_tracks[c.track].video) continue;
        if (m_selected.count(c.id)) return &c;
        if (c.id == m_spec.clip) found = &c;  // the last one, while something else is selected
    }
    return found;
}

void Editor::setRepairs(qd_id clip, const std::vector<std::array<double, 5>>& places) {
    if (m_rendering || m_exporting) return;
    if (qd_clip_set_repairs(m_project, m_seq, clip, placesText(places).c_str()) != 1) (void)m_host.ask("Spectral Repair", qd_last_error(), 1);
    edited();
}

bool Editor::removeRepair() {
    if (m_focus != "spectral" || m_spec.chosen < 0) return false;
    const ClipView* c = spectralClip();
    if (!c || std::size_t(m_spec.chosen) >= c->repairs.size()) return false;
    auto places = c->repairs;
    places.erase(places.begin() + m_spec.chosen);
    m_spec.chosen = -1;
    setRepairs(c->id, places);
    return true;
}

void Editor::spectralMade(bool wait) {
    if (!m_specWork || (!wait && !m_specWork->done)) return;
    const auto w = std::move(m_specWork);
    w->thread.join();
    if (!w->seen.empty()) m_spec.shown = std::move(w->seen), m_spec.shownFrom = w->from, m_spec.shownTo = w->to, m_spec.wide = w->wide, m_spec.high = w->high, m_spec.shownClip = w->clip, ++m_spec.stamp;
    m_host.invalidate();
}

void Editor::paintSpectral(const Rect& b) {
    const ClipView* c = spectralClip();
    if (!c || !m_project) {
        text("Select an audio clip", {b.x, b.y + b.h / 2 - 8, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    constexpr float kRuler = 20, kFoot = 34, kScale = 40;
    const Rect in{b.x, b.y + kRuler, std::max(40.f, b.w - kScale), std::max(40.f, b.h - kRuler - kFoot)};
    // What of the file the clip uses. Where time does not run evenly, all of what it reads from.
    const bool even = c->pieces.empty() && !c->remapped && !c->reverse && c->speed > 0;
    double first = c->sourceIn, last = c->sourceIn + c->duration * std::max(0.01, std::fabs(c->speed));
    if (!c->pieces.empty() || c->remapped) {
        first = 0, last = c->duration;
        for (const auto& m : m_media)
            if (m.path == c->media) last = std::max(last, m.duration);
    }
    if (m_spec.clip != c->id) m_spec.clip = c->id, m_spec.chosen = -1, m_spec.from = first, m_spec.to = last, m_spec.whole = true;
    if (m_spec.whole) m_spec.from = first, m_spec.to = last;
    const double least = 0.05, length = std::clamp(m_spec.to - m_spec.from, std::min(least, last - first), last - first);
    m_spec.from = std::clamp(m_spec.from, first, std::max(first, last - length)), m_spec.to = m_spec.from + length;
    if (m_spec.chosen >= int(c->repairs.size())) m_spec.chosen = -1;
    const double from = m_spec.from, per = length / in.w;
    const auto xOf = [=](double t) { return in.x + float((t - from) / per); };
    const auto timeAt = [=](float x) { return from + double(x - in.x) * per; };
    const auto yOf = [=](double hz) { return in.bottom() - float(upOf(hz)) * in.h; };
    const auto hzAt = [=](float y) { return pitchAt(double(in.bottom() - y) / in.h); };

    // The picture: made beside the interface; until it is there the last one is shown, stretched to where its times are.
    const int wide = std::clamp(int(in.w), 40, 2400), high = std::clamp(int(in.h), 40, 1200);
    const std::string places = placesText(c->repairs), key = std::to_string(c->id) + "|" + c->media + "|" + places + "|" + std::to_string(from) + "|" + std::to_string(length) + "|" + std::to_string(wide) + "x" + std::to_string(high);
    if (m_spec.key != key) {
        if (m_specWork) m_specWork->stop = true;
        else {
            m_spec.key = key;
            m_specWork = std::make_unique<SpectralWork>();
            SpectralWork& w = *m_specWork;
            w.clip = c->id, w.from = from, w.to = from + length, w.wide = wide, w.high = high;
            w.thread = std::thread([&w, p = m_project, path = c->media, places] {
                std::vector<std::uint8_t> seen(std::size_t(w.wide) * std::size_t(w.high));
                const auto on = [](void* user) { return static_cast<const SpectralWork*>(user)->stop ? 0 : 1; };
                if (qd_sound_spectrogram(p, path.c_str(), places.c_str(), w.from, w.to, w.wide, w.high, seen.data(), on, &w) == 1) w.seen = std::move(seen);
                w.done = true;
            });
        }
    }
    m_c->fillRect(in, rgb(0x0C0C0E));
    if (m_spec.shownClip == c->id && !m_spec.shown.empty()) {
        const std::string drawn = std::to_string(m_spec.stamp) + "|" + std::to_string(from) + "|" + std::to_string(length) + "|" + std::to_string(wide) + "x" + std::to_string(high);
        if (m_spec.drawn != drawn) {
            m_spec.drawn = drawn, ++m_spec.pictures;
            m_spec.rgba.assign(std::size_t(wide) * std::size_t(high) * 4, 255);
            static const auto kHeat = [] {
                std::array<std::array<std::uint8_t, 3>, 256> all{};
                for (std::size_t i = 0; i < 256; ++i) all[i] = heat(double(i) / 255);
                return all;
            }();
            const double each = (m_spec.shownTo - m_spec.shownFrom) / m_spec.wide;
            for (int x = 0; x < wide; ++x) {
                const double at = (from + (x + 0.5) * length / wide - m_spec.shownFrom) / each;
                const bool there = at >= 0 && at < m_spec.wide;
                for (int y = 0; y < high; ++y) {
                    const std::size_t row = std::size_t(std::min(m_spec.high - 1, y * m_spec.high / high)) * std::size_t(m_spec.wide);
                    std::ranges::copy(kHeat[there ? m_spec.shown[row + std::size_t(at)] : 0], m_spec.rgba.begin() + (std::ptrdiff_t(y) * wide + x) * 4);
                }
            }
        }
        m_c->drawImage(m_spec.rgba.data(), wide, high, wide * 4, in, "spectral", m_spec.pictures);
    }

    // Times above, pitches to the right.
    {
        static constexpr double kSteps[] = {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800};
        const double step = *std::ranges::find_if(kSteps, [&](double s) { return s / per >= 76 || s == 1800; });
        for (double t = std::ceil((from - first) / step) * step; first + t < from + length; t += step) {
            const float x = std::round(xOf(first + t));
            m_c->fillRect({x, in.y - 5, 1, 5}, T(C::rulerMajor));
            char s[24];
            const int minutes = int((t + 1e-6) / 60);
            std::snprintf(s, sizeof s, step < 1 ? "%d:%05.2f" : "%d:%02.0f", minutes, std::max(0.0, t - minutes * 60));
            if (x + 44 < in.right()) text(s, {x + 4, b.y + 3, 60, 12}, 10, C::textFaint, 400, 0, true);
        }
        for (const double hz : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0}) {
            const float y = yOf(hz);
            m_c->fillRect({in.right(), std::round(y), 4, 1}, T(C::rulerMajor));
            text(hz < 1000 ? std::to_string(int(hz)) : std::to_string(int(hz / 1000)) + "k", {in.right() + 7, std::clamp(y - 6, in.y, in.bottom() - 12), kScale - 8, 12}, 10, C::textFaint, 400, 0, true);
        }
    }
    const auto seekTo = [this, id = c->id, timeAt](const Mouse& m) {
        for (const auto& k : m_clips)
            if (k.id == id) scrubTo(k.start + std::clamp((timeAt(m.x) - k.sourceIn) / k.speed, 0.0, k.duration), true);
    };
    if (even) hit({in.x, b.y, in.w, kRuler}, "spec:ruler", Cursor::Hand).down = [this, seekTo](const Mouse& m) {
        seekTo(m);
        startDrag(seekTo, [](const Mouse&) {}, Cursor::Hand);
    };

    // A press on nothing draws a new place; the wheel comes nearer, Shift+wheel goes along.
    const auto put = [this, id = c->id, timeAt, hzAt, in, first, last](int which, const Mouse& a, const Mouse& z) {
        const auto it = std::ranges::find(m_clips, id, &ClipView::id);
        if (it == m_clips.end()) return;
        const double t0 = std::clamp(timeAt(std::min(a.x, z.x)), first, last), t1 = std::clamp(timeAt(std::max(a.x, z.x)), first, last);
        const double low = hzAt(std::min(std::max(a.y, z.y), in.bottom())), top = hzAt(std::max(std::min(a.y, z.y), in.y));
        m_spec.pulled = {t0, t1, low, top};
        m_spec.pulling = which;
    };
    const auto let = [this, id = c->id](const Mouse&) {
        const int which = std::exchange(m_spec.pulling, -2);
        const auto it = std::ranges::find(m_clips, id, &ClipView::id);
        if (which == -2 || it == m_clips.end()) return;
        auto places = it->repairs;
        const auto& p = m_spec.pulled;
        if (p[1] - p[0] < 0.002 || p[1] - p[0] > 20 || p[3] <= p[2] * 1.02) return m_host.invalidate();
        if (which < 0) places.push_back({p[0], p[1], p[2], p[3], 1}), m_spec.chosen = int(places.size()) - 1;
        else if (std::size_t(which) < places.size()) std::ranges::copy(p, places[std::size_t(which)].begin());
        setRepairs(id, places);
    };
    auto& ground = hit(in, "spec:ground", Cursor::Cross);
    ground.down = [this, put, let](const Mouse& m) {
        m_focus = "spectral", m_spec.chosen = -1;
        startDrag([put, m](const Mouse& mm) { if (std::fabs(mm.x - m.x) + std::fabs(mm.y - m.y) > 3) put(-1, m, mm); }, let, Cursor::Cross);
        m_drag->cancel = [this] { m_spec.pulling = -2; };
        m_host.invalidate();
    };
    const auto look = [this, timeAt, in, first, last](float notches, unsigned mods) {
        const double was = m_spec.to - m_spec.from;
        if (mods & ModShift) {
            m_spec.from -= notches * was * 0.1, m_spec.to = m_spec.from + was;
        } else {
            const double at = timeAt(std::clamp(m_mouse.x, in.x, in.right())), now = std::clamp(was * std::pow(0.8, double(notches)), std::min(0.05, last - first), last - first);
            m_spec.from = at - (at - m_spec.from) * now / was, m_spec.to = m_spec.from + now;
        }
        m_spec.whole = m_spec.to - m_spec.from >= last - first - 1e-6;
        m_host.invalidate();
    };
    ground.wheel = look;

    m_c->pushClip(in);
    for (int i = 0; i < int(c->repairs.size()) + (m_spec.pulling == -1 ? 1 : 0); ++i) {
        const bool fresh = i == int(c->repairs.size()), pulled = fresh || m_spec.pulling == i, chosen = fresh || m_spec.chosen == i;
        std::array<double, 4> p = m_spec.pulled;
        if (!pulled) std::copy_n(c->repairs[std::size_t(i)].begin(), 4, p.begin());
        const Rect r{xOf(p[0]), yOf(p[3]), std::max(2.f, xOf(p[1]) - xOf(p[0])), std::max(2.f, yOf(p[2]) - yOf(p[3]))};
        if (r.right() < in.x || r.x > in.right()) continue;
        const std::string id = "spec:place:" + std::to_string(i);
        m_c->fillRect(r, Color{0xFFFFFF00u | (chosen ? 0x24u : hot(id) ? 0x1Au : 0x0Au)});
        m_c->strokeRect({r.x + 0.5f, r.y + 0.5f, r.w - 1, r.h - 1}, 1, chosen ? T(C::accent) : Color{0xFFFFFF99u});
        if (fresh) continue;
        const Rect inView{std::max(r.x, in.x), std::max(r.y, in.y), std::min(r.right(), in.right()) - std::max(r.x, in.x), std::min(r.bottom(), in.bottom()) - std::max(r.y, in.y)};
        const auto grab = [this, i, r, put, let](const std::string& name, const Rect& area, int sideX, int sideY, Cursor cursor, const std::function<void(float, unsigned)>& wheel) {
            auto& h = hit(area, name, cursor);
            h.wheel = wheel;
            h.down = [this, i, r, put, let, sideX, sideY, cursor](const Mouse& m) {
                m_focus = "spectral", m_spec.chosen = i;
                startDrag([this, i, r, put, m, sideX, sideY](const Mouse& mm) {
                    const float dx = mm.x - m.x, dy = mm.y - m.y;
                    if (m_spec.pulling != i && std::fabs(dx) + std::fabs(dy) < 3) return;
                    const bool whole = !sideX && !sideY;
                    Mouse a{r.x + (whole || sideX < 0 ? dx : 0), r.y + (whole || sideY < 0 ? dy : 0)}, z{r.right() + (whole || sideX > 0 ? dx : 0), r.bottom() + (whole || sideY > 0 ? dy : 0)};
                    put(i, a, z);
                }, let, cursor);
                m_drag->cancel = [this] { m_spec.pulling = -2; };
                m_host.invalidate();
            };
        };
        grab(id, inView, 0, 0, Cursor::Move, look);
        constexpr float kEdge = 3;
        if (r.x >= in.x) grab(id + ":l", {r.x - kEdge, inView.y, 2 * kEdge, inView.h}, -1, 0, Cursor::SizeWE, look);
        if (r.right() <= in.right()) grab(id + ":r", {r.right() - kEdge, inView.y, 2 * kEdge, inView.h}, 1, 0, Cursor::SizeWE, look);
        if (r.y >= in.y) grab(id + ":t", {inView.x + kEdge, r.y - kEdge, std::max(1.f, inView.w - 2 * kEdge), 2 * kEdge}, 0, -1, Cursor::SizeNS, look);
        if (r.bottom() <= in.bottom()) grab(id + ":b", {inView.x + kEdge, r.bottom() - kEdge, std::max(1.f, inView.w - 2 * kEdge), 2 * kEdge}, 0, 1, Cursor::SizeNS, look);
    }
    if (even)
        if (const double at = c->sourceIn + (m_position - c->start) * c->speed; at >= from && at <= from + length) m_c->fillRect({std::round(xOf(at)), in.y, 1, in.h}, T(C::accent));
    m_c->popClip();

    // The place that is chosen, in figures.
    const float y = in.bottom() + kFoot / 2;
    const bool can = m_spec.chosen >= 0 && !m_rendering && !m_exporting;
    dialogButton("spec:delete", {b.right() - 72, y - 12, 62, 24}, "Delete", can, [this] { m_focus = "spectral"; removeRepair(); });
    if (m_spec.chosen < 0) {
        text(c->name, {b.x + 12, y - 7, std::max(10.f, b.w - 96), 14}, 12, C::textMuted);
        return;
    }
    const auto& now = c->repairs[std::size_t(m_spec.chosen)];
    const auto set = [this, id = c->id, i = std::size_t(m_spec.chosen)](std::size_t what, double to) {
        const auto it = std::ranges::find(m_clips, id, &ClipView::id);
        if (it == m_clips.end() || i >= it->repairs.size()) return;
        auto places = it->repairs;
        places[i][what] = to;
        if (places[i][3] > places[i][2] * 1.02) setRepairs(id, places);
    };
    float x = b.x + 12;
    const auto cell = [&](const char* name, std::size_t what, double value, const char* unit, double lo, double hi, double perPx, double times) {
        const float w = measure(shownText(name), 12);
        if (x + w + 70 > b.right() - 84) return;
        text(name, {x, y - 7, w + 4, 14}, 12, C::textMuted);
        x = valueCell(std::string("spec:v:") + name, x + w + 8, y, value, unit, lo, hi, perPx, can, [set, what, times](double to) { set(what, to / times); }) + 18;
    };
    cell("Amount", 4, std::round(now[4] * 100), "%", 0, 100, 0.5, 100);
    cell("From", 2, std::round(now[2]), "Hz", 20, now[3] / 1.05, std::max(1.0, now[2] / 100), 1);
    cell("To", 3, std::round(now[3]), "Hz", now[2] * 1.05, 20000, std::max(1.0, now[3] / 100), 1);
}

}  // namespace fd
