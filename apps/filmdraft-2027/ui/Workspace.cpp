// FilmDraft Pro 2027 - moving the workspace about by hand: a tab or a whole group is picked up, the place it would
// land in lights up, and on release the panels glide there. Tabs can be put in any order, a group's empty tab row
// carries the group, the point where dividers meet resizes both ways, and a workspace can be saved, put back or locked.
// The engine owns the layout (workspace.*); the shapes and the timing are apps/shared/Docking.h.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
namespace fs = std::filesystem;
fs::path utf8Path(const std::string& s) { return fs::path(reinterpret_cast<const char8_t*>(s.c_str())); }
std::string utf8Name(const fs::path& p) {
    const auto u = p.u8string();
    return {reinterpret_cast<const char*>(u.c_str()), u.size()};
}
bool within(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }
Json readWorkspace(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    auto j = Json::parse(ss.str());
    return j && j.value().contains("layout") ? j.value() : Json();
}
// A name that can be a file: the characters Windows refuses are left out.
std::string fileSafe(const std::string& name) {
    std::string out;
    for (const char c : name)
        if (static_cast<unsigned char>(c) >= 32 && std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos) out += c;
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out;
}
}  // namespace

bool Editor::workspaceLocked() const { return prefBool("Workspace", "Locked", false); }

const Editor::Group* Editor::groupOf(const std::string& panel) const {
    for (const auto& g : m_groups)
        if (std::find(g.panels.begin(), g.panels.end(), panel) != g.panels.end()) return &g;
    return nullptr;
}

// Picks up `panels` (one tab, or a group's tabs with the one in front first). Nothing moves until the pointer has gone
// 5 px: a click on a tab that slips by a pixel or two is a click.
void Editor::carryPanels(std::vector<std::string> panels, const Mouse& m) {
    if (panels.empty()) return;
    m_dragPanel = panels.front();
    m_dragGroup = std::move(panels);
    m_dragGrab = 14;
    m_carriedFrom = {};
    m_carried = Carried::Panel;
    m_dragging = false;
    m_dragX0 = m.x;
    m_dragY0 = m.y;
    startDrag(
        [this](const Mouse& mm) {
            if (!m_dragging && std::hypot(mm.x - m_dragX0, mm.y - m_dragY0) < 4) return;
            if (workspaceLocked()) return;
            m_dragging = true;
            findDrop(mm);
            // Along its own row a tab goes with the hand: the others step aside as it passes them, and letting go leaves
            // it where it is.
            if (m_dropZone == "tabs" && m_dragGroup.size() == 1)
                if (const Group* g = groupOf(m_dragPanel); g && g->stack == m_dropStack) {
                    const auto at = std::find(g->panels.begin(), g->panels.end(), m_dragPanel);
                    if (int(at - g->panels.begin()) != m_dropIndex)
                        workspaceCall("workspace.moveTab", "\"panel\":\"" + m_dragPanel + "\",\"index\":" + std::to_string(m_dropIndex));
                }
        },
        [this](const Mouse&) {
            if (m_dragging) dropCarried();
            m_dragging = false;
            m_dragPanel.clear();
            m_dragGroup.clear();
            m_carried = Carried::None;
            m_dropPreview = {};
            m_dropZone.clear();
            m_dropIndex = -1;
            m_light.hide();
        },
        Cursor::Arrow);
}

void Editor::findDrop(const Mouse& m) {
    m_dropPreview = {};
    m_dropZone.clear();
    m_dropStack.clear();
    m_dropIndex = -1;
    if (!m_surface.empty() || m_mouse.x < 0 || m_mouse.y < 0 || m_mouse.x >= m_w || m_mouse.y >= m_h) return;  // not in the program's window
    // Along its own row a tab is moved by its edges: the one it goes over gives way when half of it is covered. A hand that
    // drifts a little above or below the row has not left it.
    if (m_dragGroup.size() == 1)
        if (const Group* g = groupOf(m_dragPanel); g && m.x >= g->r.x && m.x < g->r.right() && m.y >= g->r.y - 24 && m.y < g->r.y + S::tabRow + 24) {
            const auto own = std::ranges::find(m_tabs, m_dragPanel, &TabPlace::panel);
            if (own != m_tabs.end()) {
                const float left = std::max(m.x - m_dragGrab - 4, g->r.x), right = left + own->r.w;
                m_dropZone = "tabs";
                m_dropStack = g->stack;
                m_dropPreview = {g->r.x, g->r.y, g->r.w, S::tabRow};
                m_dropIndex = 0;
                for (const auto& t : m_tabs) {
                    if (t.stack != g->stack || t.panel == m_dragPanel) continue;
                    const float middle = t.r.x + t.r.w / 2;
                    if (t.index < own->index ? left >= middle : right > middle) m_dropIndex = std::max(m_dropIndex, t.index < own->index ? t.index + 1 : t.index);
                }
                return;
            }
        }
    // Over a tab row: a tab of that group, between the two tabs the pointer is between.
    for (const auto& g : m_groups) {
        const Rect row{g.r.x, g.r.y, g.r.w, S::tabRow};
        if (!within(row, m.x, m.y) || g.r.w < 80) continue;
        m_dropZone = "tabs";
        m_dropStack = g.stack;
        m_dropPreview = row;
        m_dropIndex = 0;
        for (const auto& t : m_tabs)
            if (t.stack == g.stack && std::find(m_dragGroup.begin(), m_dragGroup.end(), t.panel) == m_dragGroup.end() &&
                m.x > t.r.x + t.r.w / 2)
                m_dropIndex = std::max(m_dropIndex, t.index + 1);
        // the carried tab leaves a hole in its own row, so the places after it are one lower
        for (std::size_t i = 0; i < g.panels.size(); ++i)
            if (int(i) < m_dropIndex && std::find(m_dragGroup.begin(), m_dragGroup.end(), g.panels[i]) != m_dragGroup.end()) --m_dropIndex;
        return;
    }
    const std::string req = "{\"id\":1,\"method\":\"workspace.dropTarget\",\"params\":{\"workspace\":" + m_workspace.dump(0) +
                            ",\"x\":" + std::to_string(int(m.x - m_area.x)) + ",\"y\":" + std::to_string(int(m.y - m_area.y)) +
                            ",\"width\":" + std::to_string(int(m_area.w)) + ",\"height\":" + std::to_string(int(m_area.h)) +
                            ",\"gutter\":" + std::to_string(int(S::panelGutter)) + "}}";
    auto r = Json::parse(qd_bridge_call(nullptr, req.c_str(), ""));
    if (!r || !r.value().at("result").isObject()) return;
    const Json& t = r.value().at("result");
    const std::string zone = t.at("zone").asString(), stack = t.at("stack").asString();
    if (stack.empty()) {  // along the whole window's edge
        m_dropPreview = {m_area.x + float(t.at("x").asNumber()), m_area.y + float(t.at("y").asNumber()), float(t.at("w").asNumber()),
                         float(t.at("h").asNumber())};
    } else {
        const auto g = std::find_if(m_groups.begin(), m_groups.end(), [&](const Group& x) { return x.stack == stack; });
        if (g == m_groups.end()) return;
        // a group cannot be put beside itself; its own middle is where it already is
        const bool all = std::all_of(g->panels.begin(), g->panels.end(), [this](const std::string& p) {
            return std::find(m_dragGroup.begin(), m_dragGroup.end(), p) != m_dragGroup.end();
        });
        if (all) return;
        m_dropPreview = g->r;
    }
    m_dropZone = zone;
    m_dropStack = stack;
}

void Editor::dropCarried() {
    if (m_dropZone.empty() && m_surface.empty() && m_dragGroup.size() == 1 && (m_mouse.x < 0 || m_mouse.y < 0 || m_mouse.x >= m_w || m_mouse.y >= m_h)) {
        undock(std::string(m_dragGroup.front()), m_mouse);  // let go outside: a window of its own
        return;
    }
    if (m_dropZone.empty() || m_dragGroup.empty()) return;
    const std::vector<std::string> carried = m_dragGroup;
    const std::string first = carried.front();
    auto quoted = [](const std::string& s) { return "\"" + s + "\""; };
    auto dock = [&](const std::string& panel, const std::string& stack, const std::string& zone) {
        return workspaceCall("workspace.dock", "\"panel\":" + quoted(panel) + ",\"stack\":" + quoted(stack) + ",\"zone\":" + quoted(zone));
    };
    const Group* from = groupOf(first);
    const bool tabs = m_dropZone == "tabs";
    const bool home = from && from->stack == m_dropStack;
    if (!(tabs && home) && !dock(first, m_dropStack, tabs ? "center" : m_dropZone)) return;
    // the rest of the group follows its first panel, in the order it had
    for (std::size_t i = 1; i < carried.size(); ++i)
        if (const Group* now = groupOf(first); now && std::find(now->panels.begin(), now->panels.end(), carried[i]) == now->panels.end())
            dock(carried[i], now->stack, "center");
    if (tabs)
        for (std::size_t i = 0; i < carried.size(); ++i)
            workspaceCall("workspace.moveTab", "\"panel\":" + quoted(carried[i]) + ",\"index\":" + std::to_string(m_dropIndex + int(i)));
    workspaceCall("workspace.activate", "\"panel\":" + quoted(first));
    m_focus = first;
    saveWorkspace();
}

// What a carried panel shows: the place it would go to, lit, and its tab beside the pointer.
void Editor::paintCarried(docking::Clock::time_point now) {
    if (!m_dragging || m_carried != Carried::Panel || m_dragPanel.empty()) {
        m_flow.forget("carry:in");
        m_light.hide();
        return;
    }
    if (m_dropPreview.w > 0) {
        const bool side = !m_dropStack.empty();
        m_light.show(docking::place(side ? m_dropZone : "", m_dropPreview, m_dropPreview.w * 0.3f, m_dropPreview.h * 0.3f), now);
        const auto q = m_light.shape(now);
        const Color c = T(C::textStrong);  // a quiet light, never the accent: it is a place and not a warning
        const bool own = m_dropZone == "tabs" && groupOf(m_dragPanel) && groupOf(m_dragPanel)->stack == m_dropStack;  // there the tabs themselves make room
        if (m_dropZone != "tabs") m_c->fillPolygon({q[0], q[1], q[2], q[3]}, Color{(c.rgba & 0xFFFFFF00u) | std::uint32_t(38 * m_light.strength(now))});
        if (m_dropZone == "tabs" && !own) {  // between which two tabs
            float x = m_dropPreview.x + S::tabX - S::tabGap / 2;
            int place = 0;
            for (const auto& t : m_tabs) {
                if (t.stack != m_dropStack || std::find(m_dragGroup.begin(), m_dragGroup.end(), t.panel) != m_dragGroup.end()) continue;
                if (place++ < m_dropIndex) x = t.r.right() + S::tabGap / 2 - 4;
            }
            m_c->fillRoundRect({x - 1, m_dropPreview.y + 5, 2, S::tabRow - 10}, 1, T(C::textStrong));
        }
        animatingFor(docking::kSlideMs);
    } else {
        m_light.hide();
    }
    // Along its own row the tab itself goes with the hand (paintGroup); anywhere else it hangs from where it was taken.
    if (m_dropZone == "tabs" && m_dragGroup.size() == 1 && groupOf(m_dragPanel) && groupOf(m_dragPanel)->stack == m_dropStack) return m_flow.forget("carry:in");
    // The panel itself, small: it shrinks out of its place into the hand.
    if (m_carriedFrom.w <= 0) return;
    const Rect& from = m_carriedFrom;
    const float in = m_flow.in("carry:in", 0, 1, 200), small = std::min({1.f, 260 / from.w, 180 / from.h}), k = 1 + (small - 1) * in;
    animatingFor(200);
    const Mouse at = mouseIn(m_mirrored);
    const Rect ghost{at.x - std::clamp(m_dragX0 - from.x, 0.f, from.w) * k, at.y - std::clamp(m_dragY0 - from.y, 0.f, from.h) * k, from.w * k, from.h * k};
    m_c->pushMoved({.about = ghost, .opacity = 1 - 0.2f * in});
    for (int i = 3; i > 0; --i)
        m_c->fillRoundRect({ghost.x - float(i), ghost.y - float(i) + 2, ghost.w + 2.f * float(i), ghost.h + 2.f * float(i)}, 6 + float(i), rgba(0x00000028));
    m_c->drawKept(ghost);
    m_c->strokeRoundRect(ghost, 6, 1, T(C::pillRing));
    m_c->popMoved();
}

// Where a divider that runs down meets one that runs across: both follow the pointer.
void Editor::cornerHits() {
    if (workspaceLocked()) return;
    for (const auto& v : m_gaps) {
        if (!v.horizontal) continue;
        for (const auto& h : m_gaps) {
            if (h.horizontal) continue;
            const bool crossesX = v.r.x < h.r.right() + 2 && v.r.right() > h.r.x - 2;
            const bool meetsTop = std::fabs(v.r.y - h.r.bottom()) < 3, meetsBottom = std::fabs(v.r.bottom() - h.r.y) < 3;
            const bool meetsSide = v.r.y < h.r.bottom() + 2 && v.r.bottom() > h.r.y - 2;
            if (!((crossesX && (meetsTop || meetsBottom)) || (crossesX && meetsSide))) continue;
            const Rect at{v.r.x - 4, h.r.y - 4, v.r.w + 8, h.r.h + 8};
            const std::string id = "gap:corner:" + v.split + ":" + std::to_string(v.index) + ":" + h.split + ":" + std::to_string(h.index);
            hit(at, id, Cursor::Move).down = [this, v, h, id](const Mouse&) {
                m_pressed = id;
                startDrag(
                    [this, v, h](const Mouse& m) {
                        for (const auto* g : {&v, &h})
                            workspaceCall("workspace.resize", "\"split\":\"" + g->split + "\",\"index\":" + std::to_string(g->index) + ",\"position\":" +
                                                                  std::to_string(int(std::lround(g->horizontal ? m.x - m_area.x : m.y - m_area.y))));
                    },
                    [this](const Mouse&) { saveWorkspace(); }, Cursor::Move);
            };
        }
    }
}

// ---------------------------------------------------------------- saved workspaces
// <name>.json is how the workspace is now, kept on every change so it is there next time. <name>.saved.json is how the
// person last saved it, and what Reset goes back to; without one, Reset goes back to the program's own.
std::vector<std::string> Editor::ownWorkspaces() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(utf8Path(m_host.settingsDir()) / "Workspaces", ec)) {
        const std::string name = utf8Name(e.path().filename());
        constexpr std::string_view tail = ".own.json";
        if (name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0)
            out.push_back(name.substr(0, name.size() - tail.size()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

void Editor::keepWorkspace() {  // Save Changes to this Workspace
    const auto dir = utf8Path(m_host.settingsDir()) / "Workspaces";
    const auto own = ownWorkspaces();
    const bool mine = std::find(own.begin(), own.end(), m_workspaceName) != own.end();
    saveWorkspace();
    writeOwned(dir / utf8Path(m_workspaceName + (mine ? ".own.json" : ".saved.json")), m_workspace.dump(1), "the saved workspace");
    logEvent("Workspace saved", m_workspaceName);
}

void Editor::keepWorkspaceAs(const std::string& wanted) {
    const std::string name = fileSafe(wanted);
    if (name.empty()) return;
    saveWorkspace();
    m_workspaceName = name;
    saveWorkspace();
    writeOwned(utf8Path(m_host.settingsDir()) / "Workspaces" / utf8Path(name + ".own.json"), m_workspace.dump(1), "the saved workspace");
    logEvent("Workspace saved", name);
    m_host.invalidate();
}

void Editor::resetWorkspace() {
    const auto dir = utf8Path(m_host.settingsDir()) / "Workspaces";
    Json ws = readWorkspace(dir / utf8Path(m_workspaceName + ".own.json"));
    if (ws.isNull()) ws = readWorkspace(dir / utf8Path(m_workspaceName + ".saved.json"));
    if (ws.isNull()) {
        const auto r = Json::parse(qd_bridge_call(
            nullptr, ("{\"id\":1,\"method\":\"workspace.layout\",\"params\":{\"app\":\"effect\",\"name\":" + Json(m_workspaceName).dump(0) + "}}").c_str(), ""));
        if (!r || !r.value().contains("result")) return;
        ws = Json::object();
        ws["name"] = r.value().at("result").at("name");
        ws["layout"] = r.value().at("result").at("layout");
    }
    m_workspace = ws;
    m_maximized.clear();
    m_layoutDirty = true;
    relayout();
    saveWorkspace();
    m_host.invalidate();
}

void Editor::deleteWorkspace(const std::string& name) {
    const auto own = ownWorkspaces();
    if (std::find(own.begin(), own.end(), name) == own.end()) return;
    if (m_workspaceName == name) switchWorkspace("Editing");
    std::error_code ec;
    for (const char* tail : {".own.json", ".json"}) fs::remove(utf8Path(m_host.settingsDir()) / "Workspaces" / utf8Path(name + tail), ec);
}

}  // namespace fd
