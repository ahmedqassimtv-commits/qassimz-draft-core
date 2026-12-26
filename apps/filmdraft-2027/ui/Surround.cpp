// FilmDraft Pro 2027 - sound in more channels than two: where a track stands among the speakers of a 5.1 mix, which
// channels of a multichannel mix it plays into, and the window of the Loudness Meter.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
qd_id idOf(const Json& j) { return j.asU64(0); }
constexpr const char* kSpeakers[] = {"L", "R", "C", "LFE", "Ls", "Rs"};

std::string shortDb(double v) {
    if (v <= -60) return "-\u221e";
    char s[16];
    std::snprintf(s, sizeof s, "%.0f", v);
    return s;
}
}  // namespace

std::string Editor::channelName(int channel) const {
    if (m_mixFormat == "stereo" || m_mixFormat == "mono") return channel ? "R" : "L";
    if (m_mixFormat == "5.1" && channel < 6) return kSpeakers[channel];
    return std::to_string(channel + 1);
}

// The room from above, its front at the top: the hand moves the sound in it, and beside it stand how much of the middle
// the centre speaker plays and how much goes to the low one.
void Editor::paintSurroundTray(const Json& s, const Rect& r, bool tight) {
    const qd_id id = idOf(s.at("id"));
    const std::string sid = std::to_string(id);
    const float side = tight ? 50.f : 64.f;
    const Rect tray{r.x + 2, r.y + 2, side, side};
    const std::string hid = "mix:room:" + sid;
    m_c->fillRoundRect(tray, 4, T(C::field));
    m_c->strokeRoundRect(tray, 4, 1, T(hot(hid) ? C::accent : C::fieldRing));
    const Rect room{tray.x + 7, tray.y + 7, tray.w - 14, tray.h - 14};
    m_c->fillRect({room.x + room.w / 2 - 0.5f, room.y, 1, room.h}, T(C::rulerMinor));
    m_c->fillRect({room.x, room.y + room.h / 2 - 0.5f, room.w, 1}, T(C::rulerMinor));
    const double pan = s.at("pan").asNumber(), depth = s.at("depth").asNumber(), center = s.at("center").asNumber(), low = s.at("lfe").asNumber();
    // The speakers: the two in front and the centre between them, the two behind.
    for (const auto& [x, y, on] : std::array<std::array<float, 3>, 5>{{{0, 0, 1}, {0.5f, 0, center > 0 ? 1.f : 0.f}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}}})
        m_c->fillRoundRect({room.x + x * room.w - 2.5f, room.y + y * room.h - 2.5f, 5, 5}, 1.5f, T(on > 0 ? C::rulerMajor : C::rulerMinor));
    const float px = room.x + float((pan + 1) / 2) * room.w, py = room.y + float((depth + 1) / 2) * room.h;
    m_c->fillRoundRect({px - 5, py - 5, 10, 10}, 5, T(C::accent));
    m_c->strokeRoundRect({px - 5, py - 5, 10, 10}, 5, 1, T(C::text));
    char where[64];
    std::snprintf(where, sizeof where, "  %d, %d", int(std::lround(pan * 100)), int(std::lround(depth * 100)));
    auto& h = hit(tray, hid, Cursor::Hand);
    h.tip = shownText("Balance") + where;
    h.down = [this, s, id, room](const Mouse& m) {
        const auto set = [this, s, room](const Mouse& mm) {
            const auto at = [](float v, float from, float size) {  // it holds on to the edges and the middle
                const double t = std::clamp(double((v - from) / size), 0.0, 1.0) * 2 - 1;
                for (const double stop : {-1.0, 0.0, 1.0})
                    if (std::fabs(t - stop) * size / 2 < 2.5) return stop;
                return t;
            };
            moveLevel(s, "pan", at(mm.x, room.x, room.w));
            moveLevel(s, "depth", at(mm.y, room.y, room.h));
        };
        startDrag(set, [this, id](const Mouse&) { releaseLevel(id, {"pan", "depth"}); }, Cursor::Hand);
        set(m);
    };
    h.dbl = [this, s, id](const Mouse&) {
        moveLevel(s, "pan", 0);
        moveLevel(s, "depth", 0);
        releaseLevel(id, {"pan", "depth"});
    };
    // The centre and the low channel.
    const float radius = tight ? 7.f : 9.f, kx = tray.right() + (r.right() - tray.right()) / 2 + 1, step = side / 2;
    paintKnob("mix:center:" + sid, kx, tray.y + radius + 1, radius, center, false, true, [this, s](double t) { moveLevel(s, "center", t); },
              [this, id] { releaseLevel(id, {"center"}); }, [this, s, id] { moveLevel(s, "center", 0); releaseLevel(id, {"center"}); });
    m_nextHits.back().tip = shownText("Center Percentage") + "  " + std::to_string(int(std::lround(center * 100))) + "%";
    text("C", {kx - 14, tray.y + 2 * radius + (tight ? 0.f : 2.f), 28, 10}, 8.5f, C::textMuted, 600, 1);
    const auto dbOf = [](double t) { return t <= 0.004 ? -96.0 : -60 + t * 66; };
    paintKnob("mix:lfe:" + sid, kx, tray.y + step + radius + 1, radius, low <= -60 ? 0 : (low + 60) / 66, false, true, [this, s, dbOf](double t) { moveLevel(s, "lfe", dbOf(t)); },
              [this, id] { releaseLevel(id, {"lfe"}); }, [this, s, id] { moveLevel(s, "lfe", -96); releaseLevel(id, {"lfe"}); });
    m_nextHits.back().tip = shownText("LFE Volume") + "  " + shortDb(low) + " dB";
    text("LFE", {kx - 14, tray.y + step + 2 * radius + (tight ? 0.f : 2.f), 28, 10}, 8.5f, C::textMuted, 600, 1);
}

// ---------------------------------------------------------------- Track Output Channel Assignments
// "1 & 2", "3 & 4, 7 & 8" of a track with two sides; "4 > 8" would say nothing of one with many, so it only counts.
std::string Editor::routesName(const Json& s) {
    const auto& routes = s.at("routes").asArray();
    const std::string sound = s.at("sound").asString();
    if (sound == "5.1" || sound == "adaptive" || routes.size() < 2) return "1\u2013" + std::to_string(routes.size());
    const std::uint32_t left = std::uint32_t(routes[0].asNumber()), right = std::uint32_t(routes[1].asNumber());
    std::string out;
    int pairs = 0;
    for (int p = 0; p < 16; ++p)
        if ((left >> (2 * p) & 1u) || (right >> (2 * p + 1) & 1u))
            if (++pairs == 1) out = std::to_string(2 * p + 1) + " & " + std::to_string(2 * p + 2);
    return pairs == 0 ? "\u2014" : pairs == 1 ? out : out + " +" + std::to_string(pairs - 1);
}

bool Editor::openRoutes(qd_id track) {
    const auto all = Json::parse(qd_mixer_json(m_project, m_seq, m_position));
    if (!all || !all.value().isArray()) return false;
    for (const Json& s : all.value().asArray()) {
        if (idOf(s.at("id")) != track || !s.at("routes").isArray()) continue;
        Dialog d;
        d.kind = "routes";
        d.title = s.at("name").asString();
        d.text["track"] = std::to_string(track);
        const std::string sound = s.at("sound").asString();
        d.text["sound"] = sound;
        const int from = int(s.at("routes").size()), to = int(s.at("mixChannels").asNumber());
        const bool two = sound == "standard" || sound == "mono";
        d.flag["two"] = two;
        d.choice["from"] = from, d.choice["to"] = to;
        for (int r = 0; r < from; ++r) {
            const std::uint32_t bits = std::uint32_t(s.at("routes").asArray()[std::size_t(r)].asNumber());
            for (int c = 0; c < to; ++c) d.flag[std::to_string(r) + ">" + std::to_string(c)] = bits >> c & 1u;
        }
        const int pairs = (to + 1) / 2;
        const float cell = std::clamp(540.f / float(to), 15.f, 26.f);
        d.w = two ? (pairs > 8 ? 380.f : 320.f) : std::max(340.f, 72 + cell * float(to));
        d.h = two ? 51 + 16 + float(std::min(pairs, 8)) * 28 + 58 : 51 + 40 + cell * float(from) + 58;
        m_dialog = d;
        m_editId.clear();
        m_editText = nullptr;
        m_host.invalidate();
        return true;
    }
    return false;
}

void Editor::paintRoutes(const Rect& card) {
    Dialog& d = *m_dialog;
    const Rect body = dialogFrame(card, shownText("Track Output Channel Assignments") + ": " + d.title);
    const int from = d.choice["from"], to = d.choice["to"];
    const auto key = [](int r, int c) { return std::to_string(r) + ">" + std::to_string(c); };
    if (d.flag["two"]) {  // its left and its right go together, into one pair or several
        for (int p = 0; p < (to + 1) / 2; ++p) {
            bool on = d.flag[key(0, 2 * p)] || (2 * p + 1 < to && d.flag[key(1, 2 * p + 1)]);
            const std::string label = std::to_string(2 * p + 1) + (2 * p + 1 < to ? " & " + std::to_string(2 * p + 2) : std::string());
            checkBox("routes:" + std::to_string(p), body.x + 20 + float(p / 8) * 170, body.y + 16 + float(p % 8) * 28, on, label, true, [this, p, to, key](bool now) {
                if (!m_dialog) return;
                m_dialog->flag[key(0, 2 * p)] = now;
                if (2 * p + 1 < to) m_dialog->flag[key(1, 2 * p + 1)] = now;
            });
        }
    } else {  // every channel of the track by itself: down the side what it holds, along the top where it goes
        const float cell = std::clamp(540.f / float(to), 15.f, 26.f), x0 = body.x + 52, y0 = body.y + 34, size = cell < 20 ? 8.5f : 11.f;
        const bool places = from == 6 && m_dialog->text["sound"] == "5.1";
        for (int c = 0; c < to; ++c) text(std::to_string(c + 1), {x0 + float(c) * cell, body.y + 16, cell, 13}, size, C::textMuted, 600, 1);
        for (int r = 0; r < from; ++r) {
            text(places ? kSpeakers[r] : std::to_string(r + 1), {body.x + 14, y0 + float(r) * cell + cell / 2 - 7, 30, 13}, size, C::textMuted, 600, 2);
            for (int c = 0; c < to; ++c) {
                const Rect box{x0 + float(c) * cell + 2, y0 + float(r) * cell + 2, cell - 4, cell - 4};
                const std::string id = "routes:" + key(r, c);
                bool& on = d.flag[key(r, c)];
                m_c->fillRoundRect(box, 3, T(on ? C::accent : C::field));
                m_c->strokeRoundRect(box, 3, 1, T(hot(id) ? C::text : on ? C::accent : C::fieldRing));
                hit({box.x - 2, box.y - 2, cell, cell}, id, Cursor::Hand).down = [this, k = key(r, c)](const Mouse&) {
                    if (m_dialog) m_dialog->flag[k] = !m_dialog->flag[k];
                };
            }
        }
    }
    const float by = card.bottom() - 37;
    dialogButton("routes:cancel", cancelRect(card, by), "Cancel", false, [this] { m_dialog.reset(); });
    d.primary = [this] { acceptDialog(); };
    dialogButton("routes:ok", okRect(card, by), "OK", true, [this] { acceptDialog(); });
}

void Editor::acceptRoutes() {
    const Dialog d = *m_dialog;
    m_dialog.reset();
    std::vector<unsigned> bits(std::size_t(d.choice.at("from")), 0u);
    for (int r = 0; r < d.choice.at("from"); ++r)
        for (int c = 0; c < d.choice.at("to"); ++c)
            if (const auto f = d.flag.find(std::to_string(r) + ">" + std::to_string(c)); f != d.flag.end() && f->second) bits[std::size_t(r)] |= 1u << c;
    if (!qd_track_set_routes(m_project, m_seq, std::strtoull(d.text.at("track").c_str(), nullptr, 10), bits.data(), int(bits.size()))) say(shownText(qd_last_error()));
    edited();
}

// ---------------------------------------------------------------- Loudness Meter
void Editor::paintLoudnessMeter(const SoundView& v, const Rect& r) {
    const auto got = Json::parse(qd_loudness_meter_json(m_project, m_seq, v.owner, v.effect, v.local, 0));
    const Json now = got ? got.value() : Json::object();
    if (playing()) animatingFor(150);
    const double target = v.params.at("target").value, ceiling = v.params.at("peak").value;
    const auto figure = [&](const char* key) {
        if (!now.at(key).isNumber()) return std::string("\u2014");
        char s[16];
        std::snprintf(s, sizeof s, "%.1f", now.at(key).asNumber());
        return s[0] == '-' && std::string(s) == "-0.0" ? std::string("0.0") : std::string(s);
    };
    // Two bars, the last 400 ms and the last three seconds, on a scale about the target.
    constexpr double kTop = 0, kFloor = -48;
    const float top = r.y + 22, high = 196, bottom = top + high;
    const auto yOf = [&](double lufs) { return top + float(std::clamp((kTop - lufs) / (kTop - kFloor), 0.0, 1.0)) * high; };
    const float bx = r.x + 40;
    for (int l = 0; l >= int(kFloor); l -= 6) {
        m_c->fillRect({bx - 8, std::round(yOf(l)), 6, 1}, T(C::rulerMajor));
        text(std::to_string(l), {r.x, yOf(l) - 6, 28, 12}, 10, C::textMuted, 400, 2, true);
    }
    int i = 0;
    for (const auto& [name, key, most] : std::array<std::array<const char*, 3>, 2>{{{"M", "momentary", "maxMomentary"}, {"S", "shortTerm", "maxShortTerm"}}}) {
        const Rect bar{bx + float(i++) * 34, top, 28, high};
        m_c->fillRect(bar, T(C::meterBack));
        if (now.at(key).isNumber()) {
            const double l = now.at(key).asNumber();
            const float y = yOf(l), over = yOf(target + 1);
            m_c->fillRect({bar.x, std::max(y, over), bar.w, std::max(0.f, bottom - std::max(y, over))}, T(C::meterGreen));
            if (y < over) m_c->fillRect({bar.x, y, bar.w, over - y}, T(l > target + 6 ? C::meterRed : C::meterYellow));
        }
        if (now.at(most).isNumber() && now.at(most).asNumber() > kFloor) m_c->fillRect({bar.x, yOf(now.at(most).asNumber()) - 1, bar.w, 2}, T(C::peak));
        text(name, {bar.x, bottom + 6, bar.w, 14}, 12, C::textMuted, 600, 1);
    }
    m_c->fillRect({bx - 8, std::round(yOf(target)), 34 * 2 + 10, 1.5f}, T(C::accent));  // what is aimed at
    // The figures.
    const float fx = bx + 100, fw = r.right() - fx;
    text("Integrated", {fx, top, fw, 14}, 12, C::textMuted);
    const bool has = now.at("integrated").isNumber();
    const double off = has ? now.at("integrated").asNumber() - target : 0;
    text(figure("integrated"), {fx, top + 18, 130, 38}, 32, !has ? C::textFaint : std::fabs(off) <= 1 ? C::meterGreen : off > 0 ? C::meterRed : C::meterYellow, 600, 0, true);
    text("LUFS", {fx + 8 + measure(figure("integrated"), 32, 600, true), top + 36, 50, 14}, 12, C::textMuted);
    float y = top + 74;
    const auto line = [&](const char* name, const std::string& value, const char* unit, Ink ink) {
        text(name, {fx, y, fw - 110, 14}, 12, C::textMuted);
        text(value, {r.right() - 104, y, 60, 14}, 12, ink, 600, 2, true);
        text(unit, {r.right() - 38, y, 38, 14}, 11, C::textFaint);
        y += 22;
    };
    line("Loudness Range", figure("range"), "LU", C::text);
    line("Momentary", figure("momentary"), "LUFS", C::text);
    line("Short Term", figure("shortTerm"), "LUFS", C::text);
    line("Maximum Momentary", figure("maxMomentary"), "LUFS", C::text);
    line("True Peak", figure("truePeak"), "dBTP", now.at("truePeak").isNumber() && now.at("truePeak").asNumber() > ceiling ? C::meterRed : C::text);
    // Its settings, and beginning anew.
    y = bottom + 34;
    soundSlider(v, "target", v.params.at("target").label, {r.x, y, r.w, 40});
    soundSlider(v, "peak", v.params.at("peak").label, {r.x, y + 42, r.w, 40});
    const float bw = buttonWidth("Reset", 59, 700);
    dialogButton("sw:" + std::to_string(v.effect) + ":over", {r.right() - bw, bottom + 2, bw, 22}, "Reset", false, [this, v] {
        qd_loudness_meter_json(m_project, m_seq, v.owner, v.effect, v.local, 1);
        m_host.invalidate();
    });
}

}  // namespace fd
