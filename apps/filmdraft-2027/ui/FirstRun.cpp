// FilmDraft Pro 2027 - first run: the one question asked before Home, which workspace the program opens in.
//
// It fills the window (owner, 23 December 2026: the board's card was a small still picture in the middle of a black
// screen). Four photos stand side by side from edge to edge; the chosen one opens wide and shows what that workspace
// is for with the program's own parts at work: its timeline playing cuts, its colour wheels grading the photo behind them
// (they can be dragged), a measured voice over music with its meters, a caption said word by word over its track. The words and the four choices are the board's own (FirstRun). Its step counters and the row of step
// cards are not drawn, because the other three steps do not exist, and neither are its two switches that switch
// nothing: the renderer is chosen in Preferences > Graphics, and one keyboard layout ships.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "../../shared/Waveform.h"
#include "Editor.h"
#include "FirstRunSound.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;

namespace {
struct Choice {
    const char* workspace;
    const char* about;
    const char* photo;
};
constexpr Choice kChoices[4] = {{"Editing", "Cut and arrange your story", "felucca"},
                                {"Color", "Grade with Lumetri Color and scopes", "desert"},
                                {"Audio", "Clean dialogue and mix", "interview"},
                                {"Captions and Graphics", "Titles, captions and lower thirds", "village"}};

constexpr float kGap = 12, kRadius = 14, kPad = 22;
constexpr float kOpen = 2.7f;         // how many closed cards wide the open one is
constexpr float kInMs = 460, kStaggerMs = 70, kSettleMs = 95;

Color faded(Color c, float k) { return {(c.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(float(c.a()) * std::clamp(k, 0.f, 1.f)))}; }
float smooth(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
}  // namespace

void Editor::paintFirstRun(float w, float h) {
    const auto now = std::chrono::steady_clock::now();
    auto& fr = m_firstRunView;
    const bool still = reducedMotion();
    if (!fr.on) {
        fr.on = true;
        fr.since = fr.last = now;
        for (int i = 0; i < 4; ++i) fr.open[std::size_t(i)] = i == m_firstRunWorkspace ? 1.f : 0.f;
    }
    const float dt = std::min(100.f, std::chrono::duration<float, std::milli>(now - fr.last).count());
    fr.last = now;
    // Towards the choice from wherever each card is, so choosing again half way turns round without a jump.
    for (int i = 0; i < 4; ++i) {
        float& v = fr.open[std::size_t(i)];
        const float to = i == m_firstRunWorkspace ? 1.f : 0.f;
        v = still ? to : v + (to - v) * (1 - std::exp(-dt / kSettleMs));
        if (std::fabs(to - v) < 0.0005f) v = to;
    }
    const double t = still ? 2.2 : std::chrono::duration<double>(now - fr.since).count();

    m_c->fillRect({0, 0, w, h}, T(C::pasteboard));
    const float edge = std::clamp(w * 0.04f, 28.f, 72.f), top = std::clamp(h * 0.055f, 26.f, 60.f);
    const float title = std::clamp(h * 0.042f, 24.f, 40.f), bottomBar = 40;
    text("What do you do most?", {edge, top, w - 2 * edge, title * 1.25f}, title, C::textStrong, 700);
    text("FilmDraft Pro opens in this workspace. You can switch any time from the bar at the top.",
         {edge, top + title * 1.25f + 6, w - 2 * edge, 18}, 14, C::textMuted);
    const Rect all{edge, top + title * 1.25f + 6 + 18 + 24, w - 2 * edge, 0};
    const float cardsH = std::max(160.f, h - top - bottomBar - 24 - all.y);

    float weights = 0;
    for (const float v : fr.open) weights += 1 + (kOpen - 1) * v;
    const float unit = (all.w - 3 * kGap) / weights;
    float x = all.x;
    for (int i = 0; i < 4; ++i) {
        const float cw = unit * (1 + (kOpen - 1) * fr.open[std::size_t(i)]);
        const float in = still ? 1.f : easeOut((float(t) * 1000 - float(i) * kStaggerMs) / kInMs);
        paintFirstRunCard(i, {x, all.y + 26 * (1 - in), cw, cardsH}, in, t);
        x += cw + kGap;
    }

    // The bar under them: the tips switch, and the way on.
    const float by = h - top - bottomBar;
    const Rect box{edge, by + 11, 18, 18};
    if (m_firstRunTips) {
        m_c->fillRoundRect(box, 4, T(C::accent));
        icon("check", {box.x + 3, box.y + 3, 12, 12}, C::onAccent);
    } else {
        m_c->strokeRoundRect(box, 4, 1.5f, T(hot("fr:tips") ? C::textMuted : C::textFaint));
    }
    const float tipsW = measure("Show tips while I work", 14);
    text("Show tips while I work", {box.right() + 10, by, tipsW + 4, bottomBar}, 14, C::text);
    hit({box.x - 6, by, 18 + 10 + tipsW + 12, bottomBar}, "fr:tips", Cursor::Hand).down = [this](const Mouse&) {
        m_firstRunTips = !m_firstRunTips;
        m_host.invalidate();
    };
    const float goW = std::max(132.f, measure("Continue", 14, 600) + 48), skipW = measure("Skip setup", 14);
    const Rect go{w - edge - goW, by, goW, bottomBar}, skip{go.x - 12 - skipW - 24, by, skipW + 24, bottomBar};
    m_c->fillRoundRect(go, bottomBar / 2, T(hot("fr:continue") ? rgb(0xF5B366) : C::accent));
    text("Continue", go, 14, C::onAccent, 600, 1);
    hit(go, "fr:continue", Cursor::Hand).down = [this](const Mouse&) { finishFirstRun(false); };
    text("Skip setup", skip, 14, hot("fr:skip") ? C::textStrong : C::textMuted, 400, 1);
    hit(skip, "fr:skip", Cursor::Hand).down = [this](const Mouse&) { finishFirstRun(true); };
    if (!still) animatingFor(200);  // it moves for as long as it is on the screen
}

void Editor::paintFirstRunCard(int i, const Rect& r, float in, double t) {
    const Choice& c = kChoices[i];
    const float open = m_firstRunView.open[std::size_t(i)];
    const std::string id = "fr:card" + std::to_string(i);
    const auto photo = [&](const char* name) { return m_paths.boards + "/photos/" + name + ".jpg"; };
    // Everything on a card stands on a photo, so its colours are the same in every theme.
    const Color white = rgb(0xFFFFFF), amber = T(C::accent);
    auto& h = hit(r, id, Cursor::Hand);  // under whatever the card itself offers
    h.down = [this, i](const Mouse&) {
        m_firstRunWorkspace = i;
        m_host.invalidate();
    };
    h.dbl = [this, i](const Mouse&) {
        m_firstRunWorkspace = i;
        finishFirstRun(false);
    };
    if (i == 1) gradeDemo(t);

    // The photo. Editing shows a cut sequence, so its picture follows the playhead; each shot drifts in slowly.
    static constexpr struct { const char* photo; double from, to; } kShots[3] = {{"felucca", 0, 3.0}, {"river", 3.0, 5.4}, {"market", 5.4, 8.0}};
    const double loop = 8.0, at = std::fmod(t, loop);
    if (i == 0 && open > 0.4f) {
        for (const auto& s : kShots)
            if (at >= s.from && at < s.to) m_c->drawPhoto(photo(s.photo), r, kRadius, 1.03f + 0.02f * float(at - s.from), {0.42f, 0.5f}, in);
    } else if (i == 1 && open > 0.02f && !m_firstRunView.graded.px.empty()) {
        const auto& g = m_firstRunView.graded;
        const float drift = float(0.5 - 0.5 * std::cos(t * 2 * 3.14159265 / 26.0 + i));
        m_c->drawPhoto(g.px.data(), g.w, g.h, g.w * 4, r, kRadius, 1.03f + 0.05f * drift, {0.42f + 0.1f * drift, 0.5f}, in, "first-run", m_firstRunView.stamp);
    } else {
        const float drift = float(0.5 - 0.5 * std::cos(t * 2 * 3.14159265 / 26.0 + i));
        m_c->drawPhoto(photo(c.photo), r, kRadius, 1.03f + 0.05f * drift, {i == 2 ? 0.46f : 0.42f + 0.1f * drift, 0.5f}, in);
    }
    m_c->pushClip(r);
    const float show = smooth((open - 0.55f) / 0.45f) * in;  // what the workspace does, once there is room for it

    // The words, on the dark end of the picture.
    const float fade = std::min(r.h * 0.7f, 300.f);
    m_c->fillFade({r.x, r.bottom() - fade, r.w, fade}, kRadius, rgba(0x0B0A0800), faded(rgba(0x0B0A08E6), in));
    const auto words = [&](std::string_view s, const Rect& box, float size, Color colour, Weight weight, bool wrap, Align align = Align::Leading) {
        const std::string shown = shownText(s);
        const bool ar = hasArabic(shown);
        TextStyle st;
        st.family = ar && m_arabicFont ? Fonts::arabic : Fonts::ui();
        st.size = size;
        st.weight = weight;
        st.align = align;
        st.color = colour;
        st.wrap = wrap;
        st.lineHeight = wrap || ar ? std::round(size * 1.28f) : 0;
        (void)m_c->text(shown, box, st);
    };
    const float room = r.w - 2 * kPad, nameSize = 17 + 5 * open;
    const float nameW = measure(c.workspace, nameSize, 600);
    const int lines = nameW > room ? 2 : 1;
    const float lineH = std::round(nameSize * 1.28f), aboutH = 20 * show;
    const float nameY = r.bottom() - kPad - aboutH - lineH * float(lines);
    words(c.workspace, {r.x + kPad, nameY, room, lineH * float(lines)}, nameSize, faded(white, in), Weight::SemiBold, lines > 1);
    if (show > 0) words(c.about, {r.x + kPad, r.bottom() - kPad - 17, std::max(room, 300.f), 18}, 14, faded(rgba(0xFFFFFFC4), show), Weight::Regular, false);

    // What each workspace does, just above its name, with the program's own parts. A card with little height keeps the
    // tracks that say the most.
    const float base = nameY - 16;
    const bool tall = r.h > 440;
    const Rect panel{r.x + kPad - 8, 0, room + 16, 0};
    if (show > 0 && i == 0) {
        std::vector<DemoTrack> tracks;
        if (tall) tracks.push_back({"V2", 20, 5, nullptr, {{0.7, 2.6, "Aswan", nullptr}, {5.8, 7.6, "The market", nullptr}}});
        tracks.push_back({"V1", 48, 0, nullptr, {{0, 3.0, "Felucca_01.mov", "felucca"}, {3.0, 5.4, "River_04.mov", "river"}, {5.4, 8.0, "Market_02.mov", "market"}}});
        tracks.push_back({"A1", 34, 2, firstrun::kVoice.data(), {{0, 8.0, "Narration.wav", nullptr}}});
        if (tall) tracks.push_back({"A2", 34, 3, firstrun::kMusic.data(), {{0, 8.0, "Music.wav", nullptr}}});
        float high = 24;
        for (const auto& track : tracks) high += track.h + 1;
        paintDemoTimeline({panel.x, base - high, panel.w, high}, tracks, at, show);
    } else if (show > 0 && i == 1) {
        const float high = std::clamp(r.h * 0.26f, 108.f, 150.f);
        paintDemoColour({panel.x, base - high, panel.w, high}, show);
    } else if (show > 0 && i == 2) {
        std::vector<DemoTrack> tracks{{"A1", tall ? 62.f : 48.f, 2, firstrun::kVoice.data(), {{0, 8.0, "Interview.wav", nullptr}}},
                                      {"A2", tall ? 46.f : 34.f, 3, firstrun::kMusic.data(), {{0, 3.4, "Room tone.wav", nullptr}, {3.4, 8.0, "Music.wav", nullptr}}}};
        const float high = 24 + tracks[0].h + tracks[1].h + 2, meterW = 34;
        const Rect line{panel.x, base - high, panel.w - meterW - 6, high};
        paintDemoTimeline(line, tracks, at, show);
        // The level of what the playhead is on, as the meters show it: green to -18 dB, yellow to -6, red above.
        const Rect meters{line.right() + 6, line.y, meterW, high};
        m_c->fillRoundRect(meters, 6, faded(C::panel, show));
        const std::size_t now = std::min(firstrun::kVoice.size() - 1, std::size_t(at / loop * double(firstrun::kVoice.size())));
        for (int ch = 0; ch < 2; ++ch) {
            float v = 0;
            for (std::size_t k = now > 24 ? now - 24 : 0; k <= now; ++k)  // it falls back slower than it rises
                v = std::max(v, float(firstrun::kVoice[k]) / 255 * std::pow(0.93f, float(now - k)) * (ch ? 0.86f : 0.95f));
            const Rect lane{meters.x + 7 + float(ch) * 11, meters.y + 8, 9, meters.h - 16};
            const auto yOf = [&](double db) { return lane.y + float(std::clamp(-db / 60.0, 0.0, 1.0)) * lane.h; };
            m_c->fillRect(lane, faded(C::meterBack, show));
            const float y = yOf(20 * std::log10(std::max(1e-4f, v))), yy = yOf(-18), yr = yOf(-6);
            m_c->fillRect({lane.x, std::max(y, yy), lane.w, std::max(0.f, lane.bottom() - std::max(y, yy))}, faded(C::meterGreen, show));
            if (y < yy) m_c->fillRect({lane.x, std::max(y, yr), lane.w, yy - std::max(y, yr)}, faded(C::meterYellow, show));
            if (y < yr) m_c->fillRect({lane.x, y, lane.w, yr - y}, faded(C::meterRed, show));
        }
    } else if (i == 3 && show > 0) {
        const std::string line = m_arabic ? "كل باب هنا وراه حكاية" : "Every door here has a story";
        const std::string next = m_arabic ? "والحكاية بتبدأ من هنا" : "This is where it begins";
        const std::vector<DemoTrack> tracks{{"C1", 24, 9, nullptr, {{0.3, 4.2, line.c_str(), nullptr}, {4.6, 7.7, next.c_str(), nullptr}}},
                                            {"V1", 48, 0, nullptr, {{0, 8.0, "Village_03.mov", "village"}}}};
        const float high = 24 + 24 + 48 + 2;
        paintDemoTimeline({panel.x, base - high, panel.w, high}, tracks, at, show);
        // A caption said word by word, in the language of the interface.
        const bool second = at >= 4.4;
        std::vector<std::string> said;
        for (std::istringstream words(second ? next : line); std::getline(words, said.emplace_back(), ' ');) {}
        said.pop_back();
        const double from = second ? 4.6 : 0.3, to = second ? 7.7 : 4.2;
        const float size = std::min(26.f, room / 14), space = size * 0.32f;
        TextStyle st;
        st.family = m_arabic && m_arabicFont ? Fonts::arabic : Fonts::ui();
        st.size = size;
        st.weight = Weight::SemiBold;
        std::vector<float> widths;
        float whole = -space;
        for (const auto& word : said) widths.push_back(m_c->measureText(word, st)), whole += widths.back() + space;
        const Rect plate{r.x + (r.w - whole) / 2 - 14, base - high - size - 38, whole + 28, size + 20};
        const float seen = show * smooth(float(std::min(at - from, to - at) / 0.18));  // on the picture for as long as its clip lasts
        m_c->fillRoundRect(plate, 6, faded(rgba(0x000000A6), seen));
        const int spoken = int((at - from) / 0.42);
        // The first word is where the language starts reading, whichever way the screen is laid out.
        const bool fromRight = m_arabic != m_c->mirror();
        float wx = fromRight ? plate.right() - 14 : plate.x + 14;
        for (std::size_t k = 0; k < said.size(); ++k) {
            const float left = fromRight ? wx - widths[k] : wx;
            st.color = faded(int(k) == spoken ? amber : int(k) < spoken ? white : rgba(0xFFFFFF80), seen);
            st.align = Align::Center;
            (void)m_c->text(said[k], {left - 6, plate.y, widths[k] + 12, plate.h}, st);
            wx += (widths[k] + space) * (fromRight ? -1.f : 1.f);
        }
    }
    m_c->popClip();

    if (open < 1 && !hot(id)) m_c->fillRoundRect(r, kRadius, faded(rgba(0x0B0A0847), (1 - open) * in));  // the others step back
    if (open > 0.02f) m_c->strokeRoundRect(r, kRadius, 2, faded(amber, open * in));
    if (hot(id) && open < 0.98f) m_c->strokeRoundRect(r, kRadius, 1, faded(rgba(0xFFFFFF80), (1 - open) * in));
}

void Editor::paintDemoTimeline(const Rect& at0, const std::vector<DemoTrack>& tracks, double at, float show) {
    // Time runs from the left in every language: the timeline is not mirrored, only its place is (as paintPanelBody does).
    const bool mirrored = m_c->mirror();
    const Rect r = mirrored ? Rect{m_w - at0.x - at0.w, at0.y, at0.w, at0.h} : at0;
    if (mirrored) m_c->setMirror(false);
    constexpr double kLoop = 8.0;
    const auto put = [&](const std::string& s, const Rect& box, float size, Color c, Weight weight = Weight::Regular, Align align = Align::Leading) {
        TextStyle st;
        st.family = hasArabic(s) && m_arabicFont ? Fonts::arabic : Fonts::ui();
        st.size = size;
        st.weight = weight;
        st.align = align;
        st.color = faded(c, show);
        (void)m_c->text(s, box, st);
    };
    m_c->fillRoundRect(r, 6, faded(C::panel, show));
    m_c->pushClip(r);
    const float head = 34, ruler = 22, x0 = r.x + head, wide = r.w - head - 6;
    const auto xOf = [&](double s) { return x0 + float(s / kLoop) * wide; };
    const int every = wide > 480 ? 1 : 2;
    for (int s = 0; s < int(kLoop); ++s) {
        const float x = std::round(xOf(s));
        m_c->fillRect({x, r.y + ruler - 9, 1, 9}, faded(C::rulerMajor, show));
        for (int k = 1; k < 5; ++k) m_c->fillRect({std::round(xOf(s + k / 5.0)), r.y + ruler - 4, 1, 4}, faded(C::rulerMinor, show));
        char tc[16];
        std::snprintf(tc, sizeof tc, "00:00:%02d:00", s);
        if (s % every == 0) put(tc, {x + 3, r.y + 3, 80, 11}, 9.f, C::textMuted);
    }
    float y = r.y + ruler + 2;
    const float k = m_c->scale().factor();
    for (const auto& track : tracks) {
        put(track.label, {r.x, y + (track.h - 13) / 2, head - 4, 13}, 10.5f, C::textMuted, Weight::SemiBold, Align::Center);
        const Color label = kLabels[track.colour].clip;
        for (const auto& c : track.clips) {
            const Rect clip{xOf(c.from), y, xOf(c.to) - xOf(c.from), track.h};
            const auto dark = [](Color v, float by) { return Color{std::uint32_t(v.r() * by) << 24 | std::uint32_t(v.g() * by) << 16 | std::uint32_t(v.b() * by) << 8 | v.a()}; };
            m_c->fillRoundRect(clip, 2, faded(track.sound ? dark(label, 0.48f) : label, show));
            m_c->pushClip(clip);
            if (c.photo) {  // its pictures side by side, each a little later in the shot
                const float high = track.h - 15, each = high * 16 / 9;
                int n = 0;
                for (float x = clip.x; x < clip.right(); x += each, ++n)
                    m_c->drawPhoto(m_paths.boards + "/photos/" + c.photo + ".jpg", {x, clip.y + 14, each - 0.5f, high}, 0, 1.03f + 0.03f * float(n), {0.42f, 0.5f}, show);
            }
            if (track.sound) {
                const int columns = int(std::floor(clip.w * k)), rows = int(std::floor((track.h - 14) * k));
                if (columns > 0 && rows > 3) {
                    m_waveColumns.assign(std::size_t(columns), qd_peak{});
                    constexpr double kEach = 1600 / kLoop;  // heights a second
                    for (int x = 0; x < columns; ++x) {
                        const double a = (c.from + (c.to - c.from) * x / columns) * kEach, z = (c.from + (c.to - c.from) * (x + 1) / columns) * kEach;
                        int most = 0;
                        for (int q = int(a); q <= std::min(1599, std::max(int(a), int(std::ceil(z)) - 1)); ++q) most = std::max(most, int(track.sound[q]));
                        m_waveColumns[std::size_t(x)].high = float(most) / 255;
                    }
                    const auto light = [](Color v) { const auto up = [](std::uint8_t c8) { return std::uint32_t(c8 + (255 - c8) * 0.42f); }; return Color{up(v.r()) << 24 | up(v.g()) << 16 | up(v.b()) << 8 | v.a()}; };
                    const std::uint64_t stamp = std::uint64_t(columns) << 32 | std::uint64_t(rows) << 12 | std::uint64_t(std::lround(show * 255)) << 4 | 1;
                    waveform::drawStanding(m_waveColumns, 0, rows, 1.f, faded(light(label), show), false, m_wavePixels);
                    m_c->drawImage(m_wavePixels.data(), columns, rows, columns * 4, {clip.x, clip.bottom() - float(rows) / k, float(columns) / k, float(rows) / k},
                                   std::string("first-run ") + c.name + std::to_string(int(c.from)), stamp);
                }
            }
            const float line = track.h < 30 ? y + (track.h - 14) / 2 : y;
            put(c.name, {clip.x + 6, line, std::max(0.f, clip.w - 10), 14}, 10.5f, C::white);
            m_c->popClip();
            m_c->strokeRoundRect(clip, 2, 1, faded(C::clipRing, show));
        }
        y += track.h + 1;
    }
    const float px = xOf(at);
    m_c->fillRect({px - 1.5f, r.y + ruler, 4, r.h - ruler}, faded(rgba(0x00000059), show));
    m_c->fillPolygon({{px - 5, r.y + ruler - 14}, {px + 6, r.y + ruler - 14}, {px + 6, r.y + ruler - 5}, {px + 0.5f, r.y + ruler}, {px - 5, r.y + ruler - 5}}, faded(C::accent, show));
    m_c->fillRect({px - 0.5f, r.y + ruler - 4, 2, r.h - ruler + 4}, faded(C::accent, show));
    m_c->popClip();
    m_c->strokeRoundRect(r, 6, 1, faded(rgba(0xFFFFFF1F), show));
    if (mirrored) m_c->setMirror(true);
}

// The three wheels move from one look to the next and rest on each, until the person takes one of them.
void Editor::gradeDemo(double t) {
    auto& v = m_firstRunView;
    if (v.flat.px.empty()) {
        if (!v.reading.valid()) {
            v.reading = std::async(std::launch::async, [path = m_paths.boards + "/photos/" + kChoices[1].photo + ".jpg"] {
                FirstRunView::Photo p;
                if (qd_media_thumbnail(path.c_str(), 0, 1120, 1120, nullptr, 0, &p.w, &p.h) != 1) return p;
                p.px.resize(std::size_t(p.w) * std::size_t(p.h) * 4);
                if (qd_media_thumbnail(path.c_str(), 0, 1120, 1120, p.px.data(), p.w * 4, &p.w, &p.h) != 1) p.px.clear();
                return p;
            });
            return;
        }
        if (v.reading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        v.flat = v.reading.get();
        if (v.flat.px.empty()) v.flat.px.assign(4, 0), v.flat.w = v.flat.h = 1;  // it cannot be read: the plain photo stays
    }
    if (v.flat.w < 2) return;
    if (!v.held) {
        // shadows, midtones, highlights; each x to the right, y up
        static constexpr double kLooks[4][3][2] = {{{0, 0}, {0, 0}, {0, 0}},
                                                   {{-0.62, -0.28}, {0.10, 0.02}, {0.60, 0.26}},   // teal and orange
                                                   {{0.06, -0.42}, {-0.12, -0.46}, {-0.18, -0.22}},  // blue hour
                                                   {{0.24, 0.02}, {0.46, 0.16}, {0.38, 0.30}}};     // late sun
        const double each = 3.4, turn = std::fmod(t, each * 4) / each;
        const int from = int(turn) % 4, to = (from + 1) % 4;
        const double go = smooth(float((turn - std::floor(turn) - 0.42) / 0.58));
        for (std::size_t i = 0; i < 3; ++i)
            for (std::size_t a = 0; a < 2; ++a) v.wheel[i][a] = kLooks[from][i][a] + (kLooks[to][i][a] - kLooks[from][i][a]) * go;
    }
    double moved = 0;
    for (std::size_t i = 0; i < 3; ++i)
        for (std::size_t a = 0; a < 2; ++a) moved = std::max(moved, std::fabs(v.wheel[i][a] - v.made[i][a]));
    if (moved < 0.004) return;
    v.made = v.wheel;
    // What each brightness gains in red, green and blue: the wheel's own reading of its puck, weighted by its range,
    // with the brightness taken out so that a wheel tints and does not lighten.
    std::array<std::array<int, 3>, 256> gain{};
    for (std::size_t l = 0; l < 256; ++l) {
        const double y = double(l) / 255, weight[3] = {(1 - y) * (1 - y), 4 * y * (1 - y) * 0.6, y * y};
        double c[3] = {};
        for (std::size_t i = 0; i < 3; ++i) {
            const double x = v.wheel[i][0], up = v.wheel[i][1];
            c[0] += weight[i] * x * 2 / 3;
            c[1] += weight[i] * (-x / 3 + up / 1.7320508);
            c[2] += weight[i] * (-x / 3 - up / 1.7320508);
        }
        const double mean = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
        for (std::size_t k = 0; k < 3; ++k) gain[l][k] = int(std::lround((c[k] - mean) * 118));
    }
    v.graded.w = v.flat.w, v.graded.h = v.flat.h;
    v.graded.px.resize(v.flat.px.size());
    const std::uint8_t* in = v.flat.px.data();
    std::uint8_t* out = v.graded.px.data();
    for (std::size_t n = v.flat.px.size() / 4; n > 0; --n, in += 4, out += 4) {
        const auto& g = gain[std::size_t(54 * in[0] + 183 * in[1] + 19 * in[2]) >> 8];
        out[0] = std::uint8_t(std::clamp(in[0] + g[0], 0, 255));
        out[1] = std::uint8_t(std::clamp(in[1] + g[1], 0, 255));
        out[2] = std::uint8_t(std::clamp(in[2] + g[2], 0, 255));
        out[3] = 255;
    }
    ++v.stamp;
}

void Editor::paintDemoColour(const Rect& panel, float show) {
    auto& v = m_firstRunView;
    const auto tone = [show](Color c) { return faded(c, show); };
    m_c->fillRoundRect(panel, 6, tone(C::panel));
    m_c->strokeRoundRect(panel, 6, 1, tone(rgba(0xFFFFFF1F)));
    // Three wheels and, where there is room, the picture's own RGB parade.
    const bool scope = panel.w >= 440;
    const float left = panel.x + 14, wide = (scope ? panel.w * 0.64f : panel.w) - 28;
    const float d = std::min(panel.h - 40, (wide - 28) / 3), gap = (wide - 3 * d) / 2, top = panel.y + (panel.h - d - 20) / 2;
    static constexpr const char* kNames[3] = {"Shadows", "Midtones", "Highlights"};
    for (std::size_t i = 0; i < 3; ++i) {
        const Rect w{left + float(i) * (d + gap), top, d, d};
        drawColourWheel(w, v.wheel[i][0], v.wheel[i][1], tone);
        const std::string name = shownText(kNames[i]);
        TextStyle st;
        st.family = hasArabic(name) && m_arabicFont ? Fonts::arabic : Fonts::ui();
        st.size = 11.5f;
        st.align = Align::Center;
        st.color = tone(C::textMuted);
        (void)m_c->text(name, {w.x - 12, w.bottom() + 5, d + 24, 16}, st);
        if (show < 0.9f) continue;
        auto& h = hit(w, "fr:wheel" + std::to_string(i), Cursor::Hand);
        h.down = [this, i, d](const Mouse& m) {
            m_firstRunView.held = true;
            startDrag([this, i, d, last = Mouse(m)](const Mouse& mm) mutable {
                auto& p = m_firstRunView.wheel[i];
                p[0] += double(mm.x - last.x) / (d / 2 - 12);
                p[1] -= double(mm.y - last.y) / (d / 2 - 12);
                if (const double far = std::hypot(p[0], p[1]); far > 1) p[0] /= far, p[1] /= far;
                last = mm;
                m_host.invalidate();
            }, [](const Mouse&) {}, Cursor::Hand);
        };
        h.dbl = [this, i](const Mouse&) {
            m_firstRunView.held = true;
            m_firstRunView.wheel[i] = {0, 0};
            m_host.invalidate();
        };
    }
    if (!scope || v.graded.px.empty()) return;
    const Rect box{panel.x + panel.w * 0.64f, panel.y + 12, panel.w * 0.36f - 12, panel.h - 24};
    m_c->fillRect(box, tone(C::black));
    if (show < 0.95f) return;  // a picture of its own: it comes once the panel has
    const int kHigh = 100, kWide = 3 * std::clamp(int(100 * (box.w - 8) / std::max(1.f, box.h - 8) / 3), 20, 160);
    std::vector<std::uint16_t> count(std::size_t(kWide) * std::size_t(kHigh));
    for (int y = 0; y < v.graded.h; y += 4)
        for (int x = 0; x < v.graded.w; x += 3) {
            const std::uint8_t* p = &v.graded.px[(std::size_t(y) * std::size_t(v.graded.w) + std::size_t(x)) * 4];
            for (int c = 0; c < 3; ++c) ++count[std::size_t((kHigh - 1 - p[c] * (kHigh - 1) / 255) * kWide + c * kWide / 3 + x * (kWide / 3 - 3) / v.graded.w)];
        }
    v.parade.assign(count.size() * 4, 0);
    static constexpr std::uint8_t kInk[3][3] = {{255, 92, 84}, {96, 226, 122}, {104, 150, 255}};
    for (std::size_t n = 0; n < count.size(); ++n) {
        const std::size_t c = std::min<std::size_t>(2, n % std::size_t(kWide) / std::size_t(kWide / 3));
        const int a = std::min(255, int(count[n]) * 26);
        for (std::size_t k = 0; k < 3; ++k) v.parade[n * 4 + k] = std::uint8_t(kInk[c][k] * a / 255);
        v.parade[n * 4 + 3] = std::uint8_t(a);
    }
    for (int q = 1; q < 4; ++q) m_c->fillRect({box.x, std::round(box.y + box.h * float(q) / 4), box.w, 1}, tone(rgba(0xFFFFFF1C)));
    m_c->drawImage(v.parade.data(), kWide, kHigh, kWide * 4, {box.x + 4, box.y + 4, box.w - 8, box.h - 8}, "first-run-parade", v.stamp);
}

// The arrows move between the four, Enter goes on and Escape skips.
bool Editor::firstRunKey(int vk) {
    if (vk == KeyLeft || vk == KeyRight) {
        const int step = (vk == KeyRight) != m_rtl ? 1 : -1;
        m_firstRunWorkspace = std::clamp(m_firstRunWorkspace + step, 0, 3);
        m_host.invalidate();
        return true;
    }
    if (vk == KeyEnter || vk == KeyEscape) finishFirstRun(vk == KeyEscape);
    return true;
}

void Editor::finishFirstRun(bool skipped) {
    if (skipped) m_firstRunWorkspace = 0;
    const int i = std::clamp(m_firstRunWorkspace, 0, 3);
    m_prefs[prefKey("General", "First run")] = std::string("done");
    m_prefs[prefKey("General", "Show tool tips")] = m_firstRunTips;
    savePrefs();
    m_firstRun = false;
    m_home = true;
    switchWorkspace(kChoices[i].workspace);
    m_host.invalidate();
}

}  // namespace fd
