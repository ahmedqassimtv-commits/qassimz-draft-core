// FilmDraft Pro 2027 - keys that mean something else while a panel has the focus: the same key does one thing in the
// Timeline and another in the Project panel, the Program monitor, the Track Mixer or History. A panel's key goes before
// the program's, unless the person gave that key to a command of their own (Edit > Keyboard Shortcuts).
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
struct PanelKey {
    const char *panel, *key, *command;
};
constexpr PanelKey kPanelKeys[] = {
    {"program", "Ctrl+R", "Show Rulers"},
    {"program", "Ctrl+Shift+;", "Snap in Program Monitor"},
    {"program", "Ctrl+Alt+Shift+R", "Lock Guides"},
    {"program", "Ctrl+Left", "layer:-1,0"},
    {"program", "Ctrl+Right", "layer:1,0"},
    {"program", "Ctrl+Up", "layer:0,-1"},
    {"program", "Ctrl+Down", "layer:0,1"},
    {"program", "Ctrl+Shift+Left", "layer:-5,0"},
    {"program", "Ctrl+Shift+Right", "layer:5,0"},
    {"program", "Ctrl+Shift+Up", "layer:0,-5"},
    {"program", "Ctrl+Shift+Down", "layer:0,5"},
    {"project", "Left", "item:left"},
    {"project", "Right", "item:right"},
    {"project", "Up", "item:up"},
    {"project", "Down", "item:down"},
    {"project", "Shift+Left", "items:left"},
    {"project", "Shift+Right", "items:right"},
    {"project", "Shift+Up", "items:up"},
    {"project", "Shift+Down", "items:down"},
    {"project", "Home", "item:first"},
    {"project", "End", "item:last"},
    {"project", "Page Up", "item:pageup"},
    {"project", "Page Down", "item:pagedown"},
    {"project", "Shift+O", "item:open"},
    {"project", "Shift+[", "tiles:-1"},
    {"project", "Shift+]", "tiles:1"},
    {"project", "-", "tiles:-1"},
    {"project", "=", "tiles:1"},
    {"audio_track_mixer", "Ctrl+L", "Loop"},
    {"history", "Left", "Undo"},
    {"history", "Right", "Redo"},
};
}  // namespace

bool Editor::panelKey(const std::string& key) {
    if (!m_project || m_home) return false;
    const auto* own = std::ranges::find_if(kPanelKeys, [&](const PanelKey& k) { return m_focus == k.panel && key == k.key; });
    if (own == std::end(kPanelKeys)) return false;
    std::string usual;
    for (const auto& [command, k] : premiereDefaultKeys())
        if (k == key) { usual = command; break; }
    if (commandOfKey(key) != usual) return false;  // the person chose what this key does
    const std::string run = own->command;
    if (run.starts_with("layer:")) {
        const std::size_t comma = run.find(',');
        return nudgeLayer(std::stoi(run.substr(6, comma - 6)), std::stoi(run.substr(comma + 1)));
    }
    if (run.starts_with("tiles:")) {
        m_tileZoom = std::clamp(m_tileZoom + 0.2f * float(std::stoi(run.substr(6))), 0.6f, 2.f);
        m_host.invalidate();
        return true;
    }
    if (run == "item:open") {
        if (m_selectedMedia < 0) return false;
        openInSource(m_selectedMedia);
        return true;
    }
    if (run.starts_with("item")) return stepProjectItem(run.substr(run.find(':') + 1), run.starts_with("items:"));
    return runShortcut(run);
}

// The chosen layer of a graphic, by so many pixels of the frame. One press is one step of the history.
bool Editor::nudgeLayer(int right, int down) {
    if (m_trim.active || m_multicam.on || m_exporting) return false;
    const auto held = pictureHold();
    if (!held || !held->node.isObject()) return false;
    const Step step(*this);
    moveHeldLayer(*held, right, down);
    heldChanged();
    edited();
    return true;
}

// The next item of the Project panel that way, as the panel shows them; `more` takes everything up to it too.
bool Editor::stepProjectItem(const std::string& way, bool more) {
    std::vector<ProjectRow> rows = projectRows();
    std::erase_if(rows, [this](const ProjectRow& r) { return r.bin || (!m_listView && r.depth > 0); });
    if (rows.empty()) return false;
    const float across = S::tileW * m_tileZoom + 21, high = m_listView ? 26.f : S::tileH * m_tileZoom + 43;
    const int cols = m_listView ? 1 : std::max(1, int((m_projectArea.w - 1) / across));  // as many as paintProjectGrid puts in a row
    const int page = std::max(1, int(m_projectArea.h / high)) * cols, last = int(rows.size()) - 1;
    const auto placeOf = [&](auto&& is) {
        const auto at = std::ranges::find_if(rows, is);
        return at == rows.end() ? -1 : int(at - rows.begin());
    };
    const int now = m_pickedSequence ? placeOf([this](const ProjectRow& r) { return r.sequence && r.id == m_pickedSequence; })
                                     : m_selectedMedia >= 0 ? placeOf([this](const ProjectRow& r) { return !r.sequence && r.item == m_selectedMedia; }) : -1;
    const bool back = way == (m_rtl ? "right" : "left"), on = way == (m_rtl ? "left" : "right");
    int to = now;
    if (now < 0) to = way == "last" ? last : 0;
    else if (way == "first") to = 0;
    else if (way == "last") to = last;
    else if (back) to = std::max(0, now - 1);
    else if (on) to = std::min(last, now + 1);
    else if (way == "up") to = now - cols >= 0 ? now - cols : now;
    else if (way == "down") to = now + cols <= last ? now + cols : now / cols < last / cols ? last : now;
    else if (way == "pageup") to = std::max(now % cols, now - page);
    else to = std::min(last, now + page);
    const ProjectRow& chosen = rows[std::size_t(to)];
    if (chosen.sequence) {
        if (more) return true;  // a sequence is taken alone
        m_selectedMedia = -1;
        m_picked.clear();
        m_pickedSequence = chosen.id;
    } else {
        int from = more ? placeOf([this](const ProjectRow& r) { return !r.sequence && r.id == m_pickFrom; }) : -1;
        if (from < 0 || !isPicked(rows[std::size_t(from)].item)) from = more && now >= 0 ? now : to;
        m_pickedSequence = 0;
        m_pickFrom = rows[std::size_t(from)].id;
        m_picked.clear();
        for (int i = std::min(from, to); i <= std::max(from, to); ++i)
            if (!rows[std::size_t(i)].sequence) m_picked.push_back(rows[std::size_t(i)].id);
        m_selectedMedia = chosen.item;
        m_showItem = true;
    }
    m_host.invalidate();
    return true;
}

}  // namespace fd
