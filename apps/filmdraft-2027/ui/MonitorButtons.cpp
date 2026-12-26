// FilmDraft Pro 2027 - the monitors' button bars and their Button Editor (board Monitor). Each monitor's
// transport row is a list of buttons; the "+" at its right opens the Button Editor over the monitor: every
// button in the board's order, dragged into the bar to add it (dropped where it goes), dragged out of the bar to
// remove it; Reset Layout puts the defaults back, OK keeps the bar (saved in preferences.json), Cancel drops it.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Editor.h"

#include <cstdio>
#include <cstdlib>
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

const std::vector<Editor::MonitorButton>& Editor::monitorButtons() {
    // the board's grid, row by row
    static const std::vector<MonitorButton> all{
        {"clear-in", "Clear In"}, {"clear-out", "Clear Out"}, {"mark-in", "Mark In"}, {"mark-out", "Mark Out"},
        {"go-prev-edit", "Go to Previous Edit"}, {"go-next-edit", "Go to Next Edit"}, {"go-out", "Go to Out"}, {"go-in", "Go to In"},
        {"play-in-out", "Play In to Out"}, {"loop", "Loop"},
        {"marker2", "Add Marker"}, {"next-marker", "Go to Next Marker"}, {"prev-marker", "Go to Previous Marker"},
        {"step-back", "step:-1"}, {"step-fwd", "step:1"}, {"play", "play"}, {"play-around", "Play Around"},
        {"export", "Media…"}, {"extract", "Extract"},
        {"insert", "Insert"}, {"overwrite", "Overwrite"}, {"lift", "Lift"}, {"safe-margins", "Safe Margins"},
        {"camera", "export-frame"}, {"record", "Multi-Camera Record On/Off"}, {"multicam", "Multi-Camera View"}, {"undo", "Undo"},
        {"proxy", "Toggle Proxies"},
        {"fx-mute", "Global FX Mute"}, {"rulers", "Show Rulers"}, {"guides", "Show Guides"}, {"vr", "Toggle VR Video Display"},
        {"trim-view", "Trim Edit"}, {"snap-mon", "Snap in Program Monitor"}, {"compare", "compare"},
        {"link", "opt:Gang Source and Program"}, {"speaker-off", "Mute Monitors"}, {"reset", "Revert Trim Session"}};
    return all;
}

const Editor::MonitorButton* Editor::monitorButton(const std::string& cmd) {
    for (const auto& b : monitorButtons())
        if (b.cmd == cmd) return &b;
    return nullptr;
}

std::string Editor::monitorButtonTip(const std::string& cmd) {
    if (cmd == "play") return "Play-Stop Toggle";
    if (cmd == "step:-1") return "Step Back 1 Frame";
    if (cmd == "step:1") return "Step Forward 1 Frame";
    if (cmd == "export-frame") return "Export Frame";
    if (cmd == "compare") return "Comparison View";
    if (cmd.starts_with("opt:")) return cmd.substr(4);
    if (cmd == "Media…") return "Export Media";
    return cmd;
}

std::vector<std::string> Editor::defaultBar(bool program) {
    std::vector<std::string> row{"Add Marker", "Mark In", "Mark Out", "Go to In", "step:-1", "play", "step:1", "Go to Out"};
    if (program) row.insert(row.end(), {"Lift", "Extract", "export-frame", "Safe Margins", "compare"});
    else row.insert(row.end(), {"Insert", "Overwrite", "export-frame"});
    return row;
}

std::vector<std::string>& Editor::monitorBar(bool program) {
    auto& bar = m_bars[program ? 1 : 0];
    if (!bar.loaded) {
        bar.loaded = true;
        bar.buttons = defaultBar(program);
        const std::string saved = prefString("Monitor", program ? "program buttons" : "source buttons", "");
        if (auto j = Json::parse(saved); j && j.value().isArray()) {
            std::vector<std::string> list;
            for (const Json& b : j.value().asArray())
                if (b.isString() && monitorButton(b.asString())) list.push_back(b.asString());
            bar.buttons = std::move(list);
        }
    }
    return bar.buttons;
}

bool Editor::monitorButtonEnabled(const std::string& cmd) const {
    return cmd == "play" || cmd.rfind("step:", 0) == 0 || cmd == "Go to Previous Edit" || cmd == "Go to Next Edit" || enabled(cmd);
}

void Editor::pressMonitorButton(bool program, const std::string& cmd) {
    m_sourceActive = !program;
    if (cmd == "play") togglePlay();
    else if (cmd.rfind("step:", 0) == 0) step(std::stoi(cmd.substr(5)));
    else runShortcut(cmd);
}

void Editor::openButtonEditor(bool program) {
    m_btnEdit = ButtonEditorState{};
    m_btnEdit.open = true;
    m_btnEdit.program = program;
    m_btnEdit.before = monitorBar(program);
    m_host.invalidate();
}

void Editor::closeButtonEditor(bool keep) {
    if (!m_btnEdit.open) return;
    auto& bar = monitorBar(m_btnEdit.program);
    if (keep) {
        Json list = Json::array();
        for (const auto& b : bar) list.push(Json(b));
        m_prefs[prefKey("Monitor", m_btnEdit.program ? "program buttons" : "source buttons")] = list.dump();
        savePrefs();
    } else {
        bar = m_btnEdit.before;
    }
    m_btnEdit = ButtonEditorState{};
    m_host.invalidate();
}

// Where a button dropped at x goes in the bar (between the buttons it falls between).
std::size_t Editor::barSlot(float x) const {
    std::size_t i = 0;
    for (; i < m_btnEdit.barCentres.size(); ++i)
        if (x < m_btnEdit.barCentres[i]) break;
    return i;
}

void Editor::paintButtonEditor(float w, float h) {
    if (!m_btnEdit.open) return;
    // the board's card: 476 x 228, #1E1E1E, radius 4. It opens over the monitor that owns the bar it edits, and it is
    // clamped to the window - not to the panel - so a narrow panel cannot cut it. It may overlap panels it does not
    // belong to, which is what a popup does.
    Rect pic = m_btnEdit.anchor;
#if defined(QD_UI_TEST_SEAMS)
    // A test seam, and only in a build that compiles one (QD_UI_TEST_SEAMS, off in anything that ships):
    // FILMDRAFT_CARD_ANCHOR=x,y,w,h moves the anchor the card is placed over, so a check can put it at the bottom-right
    // of the window and see the card clamped inside the window instead of hanging over its edge. The board's Editing
    // layout keeps the monitor it opens from in the top half, so at no supported size does the real anchor make the
    // clamp bite - and an unexercised clamp is not evidence.
    if (const char* a = std::getenv("FILMDRAFT_CARD_ANCHOR")) {
        float ax = 0, ay = 0, aw = 0, ah = 0;
        if (std::sscanf(a, "%f,%f,%f,%f", &ax, &ay, &aw, &ah) == 4) pic = Rect{ax, ay, aw, ah};
    }
#endif
    const float cardW = std::min(476.f, std::max(200.f, w - 16)), cardH = std::min(228.f, std::max(160.f, h - 16));
    const Rect card{std::round(std::clamp(pic.x + (pic.w - cardW) / 2, 8.f, std::max(8.f, w - cardW - 8))),
                    std::round(std::clamp(pic.y + std::max(8.f, (pic.h - cardH) / 2), 8.f, std::max(8.f, h - cardH - 8))),
                    cardW, cardH};
    m_c->fillRoundRect(card, 4, T(C::panel));
    m_c->strokeRoundRect(card, 4, 1, T(C::fieldRing));
    // The card's own rectangle, printed when asked: the check that a popup is not cut to the panel that opened it is
    // that the card is free to be wider than that panel, and a picture alone cannot say which rectangle was used.
    if (std::getenv("FILMDRAFT_LOG_CARD"))
        std::fprintf(stderr,
                     "button editor card: %g,%g %gx%g over the monitor picture %g,%g %gx%g in a %gx%g canvas\n",
                     double(card.x), double(card.y), double(card.w), double(card.h), double(pic.x), double(pic.y),
                     double(pic.w), double(pic.h), double(w), double(h));
    auto& blocker = hit(card, "be:card");  // clicks on the card do not reach the picture under it
    blocker.down = [](const Mouse&) {};
    text("Button Editor", {card.x + 12, card.y + 11, 200, 14}, 12, C::textStrong);
    const auto& all = monitorButtons();
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Rect cell{card.x + 18 + float(i % 9) * 50.5f, card.y + 38 + float(i / 9) * 36, 32, 32};
        const std::string id = "be:" + all[i].cmd;
        hoverGround(id, cell, 3, C::hoverFill);
        icon(all[i].icon, {cell.x + 8, cell.y + 8, 16, 16}, lit(id, C::textStrong, C::text));
        auto& h = hit(cell, id, Cursor::Hand);
        h.tip = monitorButtonTip(all[i].cmd);
        h.down = [this, cmd = all[i].cmd](const Mouse& m) {
            m_btnEdit.dragging = cmd;
            m_btnEdit.dragFromBar = -1;
            m_btnEdit.dragAt.x = m.x; m_btnEdit.dragAt.y = m.y;
            startDrag([this](const Mouse& mm) { m_btnEdit.dragAt.x = mm.x; m_btnEdit.dragAt.y = mm.y; m_host.invalidate(); },
                      [this](const Mouse& mm) { dropMonitorButton(mm.x, mm.y); }, Cursor::Hand);
        };
    }
    dialogButton("be:reset", {card.x + 12, card.y + 190, 96, 26}, "Reset Layout", false, [this] {
        monitorBar(m_btnEdit.program) = defaultBar(m_btnEdit.program);
        m_host.invalidate();
    });
    dialogButton("be:ok", {card.x + 332, card.y + 190, 58, 26}, "OK", true, [this] { closeButtonEditor(true); });
    dialogButton("be:cancel", {card.x + 397, card.y + 190, 67, 26}, "Cancel", false, [this] { closeButtonEditor(false); });
    // the button being dragged follows the pointer
    if (!m_btnEdit.dragging.empty())
        if (const MonitorButton* b = monitorButton(m_btnEdit.dragging)) {
            const Rect r{m_btnEdit.dragAt.x - 13, m_btnEdit.dragAt.y - 14, 26, 28};
            m_c->fillRoundRect(r, 3, T(C::controlRaised));
            icon(b->icon, {r.x + 5.5f, r.y + 6.5f, 15, 15}, C::textStrong);
        }
}

void Editor::dropMonitorButton(float x, float y) {
    auto& bar = monitorBar(m_btnEdit.program);
    const std::string cmd = m_btnEdit.dragging;
    const int from = m_btnEdit.dragFromBar;
    m_btnEdit.dragging.clear();
    m_btnEdit.dragFromBar = -1;
    const Rect& r = m_btnEdit.barRect;
    const bool onBar = r.w > 0 && x >= r.x - 20 && x <= r.right() + 20 && y >= r.y - 12 && y <= r.bottom() + 12;
    if (from >= 0 && std::size_t(from) < bar.size()) bar.erase(bar.begin() + from);  // moved or dragged out
    if (onBar && !cmd.empty()) {
        std::size_t at = barSlot(x);
        if (from >= 0 && std::size_t(from) < at) --at;  // the slots after it moved left by one
        bar.insert(bar.begin() + std::ptrdiff_t(std::min(at, bar.size())), cmd);
    }
    m_host.invalidate();
}

}  // namespace fd
