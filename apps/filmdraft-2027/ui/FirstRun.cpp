// FilmDraft Pro 2027 - first run: the one question asked before Home, which workspace the program opens in.
//
// It fills the window (owner, 23 December 2026: the board's card was a small still picture in the middle of a black
// screen). Four photos stand side by side from edge to edge; the chosen one opens wide and shows what that workspace
// is for while it happens: cuts under a moving playhead, a grade wiped over the flat picture, a voice, a caption said
// word by word. The words and the four choices are the board's own (FirstRun). Its step counters and the row of step
// cards are not drawn, because the other three steps do not exist, and neither are its two switches that switch
// nothing: the renderer is chosen in Preferences > Graphics, and one keyboard layout ships.
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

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

    // The photo. Editing shows a cut sequence, so its picture follows the playhead; each shot drifts in slowly.
    static constexpr struct { const char* photo; double from, to; } kShots[3] = {{"felucca", 0, 3.0}, {"river", 3.0, 5.4}, {"market", 5.4, 8.0}};
    const double loop = 8.0, at = std::fmod(t, loop);
    if (i == 0 && open > 0.4f) {
        for (const auto& s : kShots)
            if (at >= s.from && at < s.to) m_c->drawPhoto(photo(s.photo), r, kRadius, 1.03f + 0.02f * float(at - s.from), {0.42f, 0.5f}, in);
    } else {
        const float drift = float(0.5 - 0.5 * std::cos(t * 2 * 3.14159265 / 26.0 + i));
        m_c->drawPhoto(photo(c.photo), r, kRadius, 1.03f + 0.05f * drift, {i == 2 ? 0.46f : 0.42f + 0.1f * drift, 0.5f}, in);
    }
    m_c->pushClip(r);
    const float show = smooth((open - 0.55f) / 0.45f) * in;  // what the workspace does, once there is room for it

    // Colour: the flat picture on one side of a line that travels, the grade on the other.
    if (i == 1 && show > 0) {
        const float split = r.x + r.w * (0.5f + 0.27f * float(std::sin(t * 2 * 3.14159265 / 8.0)));
        m_c->pushClip({r.x, r.y, split - r.x, r.h});
        m_c->fillRoundRect(r, kRadius, faded(rgba(0x8C8E92A6), show));
        m_c->popClip();
        m_c->fillRect({split - 0.5f, r.y, 1.5f, r.h}, faded(white, 0.9f * show));
        const Rect grip{split - 13, r.y + r.h * 0.38f - 13, 26, 26};
        m_c->fillRoundRect(grip, 13, faded(white, show));
        m_c->polyline({{split - 3, grip.y + 9}, {split - 7, grip.y + 13}, {split - 3, grip.y + 17}}, 1.5f, faded(rgb(0x1C1206), show));
        m_c->polyline({{split + 3, grip.y + 9}, {split + 7, grip.y + 13}, {split + 3, grip.y + 17}}, 1.5f, faded(rgb(0x1C1206), show));
    }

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

    // What each workspace does, just above its name. Time runs from the left in every language.
    const float px = r.x + kPad, pw = room, base = nameY - 18;
    const auto lane = [&](double from, double to, float y, float lh, Color colour) {  // seconds of the loop
        const float a = float(from / loop) * pw, b = float(to / loop) * pw - 2;
        const Rect clip = m_c->mirror() ? Rect{px + pw - b, y, b - a, lh} : Rect{px + a, y, b - a, lh};
        m_c->fillRoundRect(clip, 4, faded(colour, show));
        return clip;
    };
    const auto tx = [&](double s) { const float d = float(s / loop) * pw; return m_c->mirror() ? px + pw - d : px + d; };
    if (i == 0 && show > 0) {
        const float y = base - 78;
        (void)lane(0.7, 2.6, y, 20, rgb(0xE3A24C));
        for (const auto& s : kShots) {
            const Rect clip = lane(s.from, s.to, y + 24, 30, rgb(0x7B6EDB));
            m_c->drawPhoto(photo(s.photo), {m_c->mirror() ? clip.right() - 43 : clip.x + 3, clip.y + 3, 40, 24}, 2, 1, {0.42f, 0.5f}, show);
        }
        const Rect sound = lane(0, 8.0, y + 58, 20, rgb(0x1F8A67));
        for (float bx = sound.x + 6; bx < sound.right() - 5; bx += 4) {
            const float k = std::fabs(std::sin(bx * 0.37f) * std::sin(bx * 0.071f + 1.3f)), bh = 2 + 12 * k;
            m_c->fillRect({bx, sound.y + 10 - bh / 2, 2, bh}, faded(rgba(0xBFF0DCD0), show));
        }
        const float head = tx(at);
        m_c->fillRect({head - 1, y - 8, 2, 90}, faded(amber, show));
        m_c->fillPolygon({{head - 6, y - 16}, {head + 6, y - 16}, {head + 6, y - 9}, {head, y - 3}, {head - 6, y - 9}}, faded(amber, show));
    } else if (i == 1 && show > 0) {
        const float d = std::min(58.f, (pw - 40) / 3), y = base - d;
        for (int k = 0; k < 3; ++k) {
            const Rect wheel{px + float(k) * (d + 18), y, d, d};
            m_c->fillRoundRect(wheel, d / 2, faded(rgba(0x0000008C), show));
            m_c->strokeRoundRect(wheel, d / 2, 2, faded(rgba(0xFFFFFF66), show));
            const double turn = t * (0.55 + 0.12 * k) + k * 2.1;
            const float reach = d * (0.17f + 0.06f * float(std::sin(t * 0.7 + k)));
            const float cx = wheel.x + d / 2, cy = wheel.y + d / 2, hx = cx + reach * float(std::cos(turn)), hy = cy + reach * float(std::sin(turn));
            m_c->polyline({{cx, cy}, {hx, hy}}, 1.5f, faded(rgba(0xFFFFFF99), show));
            m_c->fillRoundRect({hx - 5, hy - 5, 10, 10}, 5, faded(amber, show));
        }
    } else if (i == 2 && show > 0) {
        // A voice going by: the words behind the middle line have been said.
        const float high = 64, mid = base - high / 2, step = 6;
        const int n = int(pw / step);
        const double move = t * 11;
        const float slide = float(move - std::floor(move)) * step;
        for (int k = 0; k <= n; ++k) {
            const double s = std::floor(move) + k;
            const double phrase = std::max(0.0, 0.35 + 0.75 * std::sin(s * 0.115)), voice = std::fabs(std::sin(s * 0.93) * 0.6 + std::sin(s * 0.41 + 2) * 0.4);
            const float bh = 3 + (high - 3) * float(std::clamp(phrase * voice, 0.0, 1.0)), off = float(k) * step - slide;
            if (off < 0 || off > pw - 3) continue;
            m_c->fillRoundRect({m_c->mirror() ? px + pw - off - 3 : px + off, mid - bh / 2, 3, bh}, 1.5f, faded(off < pw / 2 ? amber : rgba(0xFFFFFFB0), show));
        }
        m_c->fillRect({px + pw / 2 - 1, mid - high / 2 - 4, 1.5f, high + 8}, faded(white, show));
    } else if (i == 3 && show > 0) {
        // A caption said word by word, in the language of the interface.
        static const std::vector<std::string> kEnglish{"Every", "door", "here", "has", "a", "story"}, kArabic{"كل", "باب", "هنا", "وراه", "حكاية"};
        const auto& said = m_arabic ? kArabic : kEnglish;
        const float size = std::min(24.f, pw / 13), space = size * 0.32f;
        TextStyle st;
        st.family = m_arabic && m_arabicFont ? Fonts::arabic : Fonts::ui();
        st.size = size;
        st.weight = Weight::SemiBold;
        std::vector<float> widths;
        float whole = -space;
        for (const auto& word : said) widths.push_back(m_c->measureText(word, st)), whole += widths.back() + space;
        const Rect plate{r.x + (r.w - whole) / 2 - 14, base - size - 22, whole + 28, size + 20};
        m_c->fillRoundRect(plate, 6, faded(rgba(0x000000A6), show));
        const int spoken = int(std::fmod(t, 0.42 * double(said.size() + 3)) / 0.42);
        // The first word is where the language starts reading, whichever way the screen is laid out.
        const bool fromRight = m_arabic != m_c->mirror();
        float wx = fromRight ? plate.right() - 14 : plate.x + 14;
        for (std::size_t k = 0; k < said.size(); ++k) {
            const float left = fromRight ? wx - widths[k] : wx;
            st.color = faded(int(k) == spoken ? amber : int(k) < spoken ? white : rgba(0xFFFFFF80), show);
            st.align = Align::Center;
            (void)m_c->text(said[k], {left - 6, plate.y, widths[k] + 12, plate.h}, st);
            wx += (widths[k] + space) * (fromRight ? -1.f : 1.f);
        }
    }
    m_c->popClip();

    if (open < 1 && !hot(id)) m_c->fillRoundRect(r, kRadius, faded(rgba(0x0B0A0847), (1 - open) * in));  // the others step back
    if (open > 0.02f) m_c->strokeRoundRect(r, kRadius, 2, faded(amber, open * in));
    if (hot(id) && open < 0.98f) m_c->strokeRoundRect(r, kRadius, 1, faded(rgba(0xFFFFFF80), (1 - open) * in));
    auto& h = hit(r, id, Cursor::Hand);
    h.down = [this, i](const Mouse&) {
        m_firstRunWorkspace = i;
        m_host.invalidate();
    };
    h.dbl = [this, i](const Mouse&) {
        m_firstRunWorkspace = i;
        finishFirstRun(false);
    };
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
