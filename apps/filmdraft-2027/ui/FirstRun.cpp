// FilmDraft Pro 2027 - first run (board FirstRun, its drawn Workspace step): which workspace the program opens in,
// and whether tips are shown while working. The board draws four steps; only the Workspace step has a board, so the
// step list shows the one step that exists and the program goes straight from it to Home.
#include <algorithm>
#include <cmath>
#include <string>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
// The board's own geometry, in its design px (FirstRun is 1200 x 660).
constexpr float kCardW = 1200, kCardH = 660;
constexpr float kCardsY = 186.53f, kCardBoxW = 183, kCardBoxH = 179.94f;
constexpr float kRadioY = 300.47f;
constexpr float kCardsX[4] = {216, 411, 606, 801};
constexpr float kCheckY = 390.47f;
constexpr float kCheckX = 216;
constexpr float kBackX = 855.11f, kBackW = 47.8f, kButtonY = 439.47f, kContinueX = 912.91f, kContinueW = 71.09f;
constexpr float kStepY = 495.47f, kStepW = 197.5f, kStepH = 92, kStepX = 397.5f;
constexpr float kDotsY = 447.47f;
const char* kWorkspaces[4] = {"Editing", "Color", "Audio", "Captions and Graphics"};
}  // namespace

void Editor::paintFirstRun(float w, float h) {
    if (!m_firstRunBoard) {
        if (auto b = loadBoard(m_paths.boards, "FirstRun")) m_firstRunBoard = std::make_shared<Board>(std::move(b.value()));
        else {  // no board to draw: there is nothing to ask, so the program opens
            m_firstRun = false;
            return;
        }
    }
    const Board& bd = *m_firstRunBoard;
    const float zoom = std::min({1.f, (w - 40) / kCardW, (h - 40) / kCardH});
    const float ox = std::round((w - kCardW * zoom) / 2), oy = std::round((h - kCardH * zoom) / 2);
    auto sx = [&](float v) { return ox + v * zoom; };
    auto sy = [&](float v) { return oy + v * zoom; };
    auto near = [](float a, float b) { return std::abs(a - b) < 0.75f; };
    // What the program draws live: the card rings and radios (the choice), the one checkbox it can honour, the
    // buttons, the step list, the step label and the progress bar. Everything else is the board.
    auto skip = [&](const BoardItem& it) {
        if (it.kind == BoardItem::Kind::Text) {
            static const char* kHidden[] = {"STEP 2 OF 4", "Step 1 · done", "Welcome", "Sign in, or continue offline",
                                            "Step 2",          "Workspace",      "Pick where you start",
                                            "Step 3",          "Media and cache", "Where proxies and cache go",
                                            "Step 4",          "First project",  "Open the sample project or start new",
                                            "Back",            "Continue",       "Show tips while I work",
                                            "Use Premiere Pro keyboard shortcuts", "Turn on GPU acceleration"};
            for (const char* s : kHidden)
                if (it.text == s) return true;
            return false;
        }
        if (it.kind == BoardItem::Kind::Box) {
            if (near(it.r.y, kCardsY) && near(it.r.w, kCardBoxW)) return true;  // a card's ring
            if (near(it.r.y, kRadioY) && near(it.r.w, 14)) return true;         // a card's radio
            if (near(it.r.y, kCheckY) && near(it.r.w, 14)) return true;         // a checkbox
            if (near(it.r.y, kStepY) && near(it.r.w, kStepW)) return true;      // a step card
            if (near(it.r.y, kButtonY) && it.r.h < 30) return true;             // Back / Continue
            if (near(it.r.y, kDotsY)) return true;                              // the progress dots
            return false;
        }
        if (it.kind == BoardItem::Kind::Image) return near(it.r.y, 392.47f) && near(it.r.w, 10);  // a check glyph
        return false;
    };
    drawBoard(*m_c, bd, ox, oy, zoom, skip, nullptr);

    // STEP 1 OF 1: the one step this build has (the board's flow has four; three have no board).
    text("STEP 1 OF 1", {sx(216), sy(96), 200 * zoom, 14 * zoom}, 11 * zoom, C::accent, 600);

    // The four workspaces as the board's cards; the chosen one takes the board's own selected ring and radio.
    for (int i = 0; i < 4; ++i) {
        const bool on = m_firstRunWorkspace == i;
        const Rect card{sx(kCardsX[i]), sy(kCardsY), kCardBoxW * zoom, kCardBoxH * zoom};
        if (on) m_c->strokeRoundRect(card, 6 * zoom, 2 * zoom, T(C::accent));
        else m_c->strokeRoundRect(card, 6 * zoom, 1, T(rgba(0xFFFFFF14)));
        const Rect radio{sx(kCardsX[i] + 8), sy(kRadioY), 14 * zoom, 14 * zoom};
        m_c->strokeRoundRect(radio, 7 * zoom, (on ? 4.f : 1.5f) * zoom, T(on ? C::accent : C::textFaint));
        hit(card, "fr:card" + std::to_string(i), Cursor::Hand).down = [this, i](const Mouse&) {
            m_firstRunWorkspace = i;
            m_host.invalidate();
        };
    }

    // The board's three checkboxes. The first has a real setting behind it (Preferences > General > Show tool tips);
    // the other two are drawn disabled with the reason, because the program has nothing to switch yet: one keyboard
    // layout ships, and GPU or software rendering is chosen per project in New Project.
    struct Box {
        float x;
        const char* label;
        bool on, enabled;
        const char* why;
    };
    const Box boxes[3] = {{kCheckX, "Show tips while I work", m_firstRunTips, true, nullptr},
                          {380.23f, "Use Premiere Pro keyboard shortcuts", false, false,
                           "One keyboard layout ships today (FilmDraft Pro Default, which is Premiere's): a second layout would have to exist for this to switch between them."},
                          {627.16f, "Turn on GPU acceleration", false, false,
                           "GPU or software rendering is chosen for each project in New Project, so there is no global switch yet."}};
    for (const Box& bx : boxes) {
        const Rect check{sx(bx.x), sy(kCheckY), 14 * zoom, 14 * zoom};
        if (bx.on) {
            m_c->fillRoundRect(check, 3 * zoom, T(C::accent));
            icon("check", {check.x + 2 * zoom, check.y + 2 * zoom, 10 * zoom, 10 * zoom}, C::onAccent);
        } else {
            m_c->strokeRoundRect(check, 3 * zoom, 1.5f * zoom, T(bx.enabled ? C::textFaint : C::textOff));
        }
        text(bx.label, {sx(bx.x + 22), sy(kCheckY), 200 * zoom, 14 * zoom}, 12 * zoom, bx.enabled ? C::text : C::textOff);
        auto& h = hit({check.x - 3, check.y - 3, 200 * zoom, check.h + 6}, std::string("fr:box:") + bx.label);
        if (!bx.enabled) {
            h.tipWhy = bx.why;
            h.cursor = Cursor::Arrow;
            continue;
        }
        h.cursor = Cursor::Hand;
        h.down = [this](const Mouse&) {
            m_firstRunTips = !m_firstRunTips;
            m_host.invalidate();
        };
    }

    // Back has nothing to go back to (this is the first step), so it is drawn disabled, as on the board's colours.
    const Rect back{sx(kBackX), sy(kButtonY), kBackW * zoom, 24 * zoom};
    m_c->fillRoundRect(back, 12 * zoom, T(C::control));
    text("Back", {back.x, back.y + 4 * zoom, back.w, 15 * zoom}, 12 * zoom, C::textOff, 400, 1);
    const Rect cont{sx(kContinueX), sy(kButtonY), kContinueW * zoom, 24 * zoom};
    m_c->fillRoundRect(cont, 12 * zoom, T(hot("fr:continue") ? rgb(0xF5B366) : C::accent));
    text("Continue", {cont.x, cont.y + 4 * zoom, cont.w, 15 * zoom}, 12 * zoom, C::onAccent, 600, 1);
    hit(cont, "fr:continue", Cursor::Hand).down = [this](const Mouse&) { finishFirstRun(false); };
    hit({sx(787.34f), sy(kButtonY), 58 * zoom, 24 * zoom}, "fr:skip", Cursor::Hand).down = [this](const Mouse&) { finishFirstRun(true); };

    // The step list: the one step that exists, in the board's step-2 card.
    const Rect step{sx(kStepX), sy(kStepY), kStepW * zoom, kStepH * zoom};
    m_c->fillRoundRect(step, 6 * zoom, T(rgb(0x1E1E1E)));
    m_c->strokeRoundRect(step, 6 * zoom, 1, T(C::accent));
    text("Step 1", {sx(kStepX + 12), sy(kStepY + 11), 120 * zoom, 13 * zoom}, 11 * zoom, C::accent);
    text("Workspace", {sx(kStepX + 12), sy(kStepY + 31), 160 * zoom, 14 * zoom}, 12 * zoom, C::textStrong);
    text("Pick where you start", {sx(kStepX + 12), sy(kStepY + 51), 180 * zoom, 14 * zoom}, 11.5f * zoom, C::textFaint);

    // The progress bar: one step, so one amber segment (the board's four dots mark four steps).
    m_c->fillRoundRect({sx(216), sy(kDotsY), 28 * zoom, 8 * zoom}, 4 * zoom, T(C::accent));
}

void Editor::finishFirstRun(bool skipped) {
    if (skipped) m_firstRunWorkspace = 0;
    const int i = std::clamp(m_firstRunWorkspace, 0, 3);
    m_prefs[prefKey("General", "First run")] = std::string("done");
    m_prefs[prefKey("General", "Show tool tips")] = m_firstRunTips;
    savePrefs();
    m_firstRun = false;
    m_home = true;
    switchWorkspace(kWorkspaces[i]);
    m_host.invalidate();
}

}  // namespace fd
