// FotoDraft 2027 - filter plug-ins made for Photoshop: found in the background, put at the end of the Filter menu under
// the names of their makers, and run in a process of their own while the picture waits.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

void Editor::PluginGone::operator()(qd_photo_plugin* p) const { qd_photo_plugin_close(p); }

void Editor::lookForPlugins(bool wait) {
    Json folders = Json::array();
    if (const std::string own = setting("plugins.folder"); turnedOn("plugins.extra") && !own.empty()) folders.push(Json(own));
    m_pluginSearch = std::async(std::launch::async, [f = folders.dump(0)] { return std::string(qd_photo_plugins_json(f.c_str())); });
    if (wait) placePlugins(true);
    redraw();
}
// What was found goes at the end of the Filter menu, a row for every maker with its filters inside.
void Editor::placePlugins(bool wait) {
    if (!m_pluginSearch.valid() || (!wait && m_pluginSearch.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return;
    auto j = Json::parse(m_pluginSearch.get());
    m_plugins = j && j->isArray() ? std::move(*j) : Json::array();
    const auto menu = std::ranges::find_if(m_asItComes.menus, [](const Menu& m) { return std::ranges::any_of(m.items, [](const Row& r) { return r.ui == "filter.last"; }); });
    if (menu == m_asItComes.menus.end()) return;
    std::erase_if(menu->items, [](const Row& r) { return r.dynamic == "plugins"; });
    std::vector<Row> makers;
    for (const Json& p : m_plugins.asArray()) {
        Row r;
        r.label = p.at("name").asString();
        r.ui = "plugin.run";
        r.args = object({{"plugin", p}});
        r.needs = "pixels";
        r.later = p.at("why").asString();
        const std::string maker = p.at("category").asString();
        auto at = std::ranges::find(makers, maker, &Row::label);
        if (at == makers.end()) { Row m; m.label = maker; m.dynamic = "plugins"; makers.push_back(std::move(m)); at = std::prev(makers.end()); }
        at->items.push_back(std::move(r));
    }
    if (!makers.empty()) { Row line; line.separator = true; line.dynamic = "plugins"; menu->items.push_back(std::move(line)); std::ranges::move(makers, std::back_inserter(menu->items)); }
    customise();
    redraw();
}

void Editor::runPlugin(const Json& plugin, bool silent) {
    if (m_plugin.busy || !photo()) return;
    finishTool(true);
    const auto rgb = [](const std::string& c) { const auto v = std::strtoul(c.size() == 7 ? c.c_str() + 1 : "0", nullptr, 16); return Json(Json::Array{Json(static_cast<int>(v >> 16 & 255)), Json(static_cast<int>(v >> 8 & 255)), Json(static_cast<int>(v & 255))}); };
    const std::array<int, 4> at = m_host.place();
    const auto options = [&](bool quiet) { return object({{"title", Json(doc()->name)}, {"fore", rgb(m_front)}, {"back", rgb(m_back)}, {"window", Json(Json::Array{Json(at[0]), Json(at[1]), Json(at[2]), Json(at[3])})}, {"silent", Json(quiet)}}).dump(0); };
    // The process of the last one is still there: it is asked again, and remembers. Another one, or one that has ended, begins anew.
    const std::string which = plugin.dump(0);
    bool begun = m_plugin.run && m_plugin.which == which && qd_photo_plugin_again(m_plugin.run.get(), photo(), options(silent).c_str());
    if (!begun) {
        m_plugin.run.reset(qd_photo_plugin_start(photo(), which.c_str(), options(false).c_str()));
        begun = m_plugin.run != nullptr;
    }
    m_plugin.which = which;
    if (!begun) { fails(); return; }
    m_plugin.what = plugin;
    m_plugin.busy = true;
    m_plugin.stopping = false;
    m_plugin.doc = doc()->key;
    m_plugin.born = m_clock;
    m_plugin.percent = 0;
    closeMenus();
    redraw();
}
void Editor::watchPlugin() {
    if (!m_plugin.busy) return;
    redraw();
    const int state = qd_photo_plugin_state(m_plugin.run.get(), &m_plugin.percent);
    if (!state) return;
    m_plugin.busy = false;
    m_host.front();
    if (state == 2) return;
    const std::string name = m_plugin.what.at("name").asString();
    if (state < 0) { say(name + ": " + qd_photo_last_error()); return; }
    if (!doc() || doc()->key != m_plugin.doc || !qd_photo_plugin_apply(m_plugin.run.get(), photo())) { fails(); return; }
    m_lastFilter = "plugin";
    m_lastFilterArgs = m_plugin.what;
    refresh();
}
void Editor::stopPlugin() {
    if (!m_plugin.busy) return;
    m_plugin.stopping = true;
    qd_photo_plugin_cancel(m_plugin.run.get());
    redraw();
}
void Editor::drawPlugin() {
    if (!m_plugin.busy) return;
    const float in = since(m_plugin.born, motion::openMs);
    m_painter.place(in, 0);
    m_c->fillRect({0, 0, m_w, m_h}, rgba(0x00000099));
    hit({0, 0, m_w, m_h}, "plugin.behind").down = [](const Mouse&) {};
    const Rect r{std::round((m_w - 380) / 2), std::round((m_h - 178) / 2), 380, 178};
    m_painter.place(in, (1 - in) * motion::openRise);
    card(r, m_plugin.what.at("name").asString());
    text(m_plugin.stopping ? "Stopping\u2026" : m_plugin.percent ? "Working on the picture" : "The plug-in's own window is open, or it is reading the picture", {r.x + 16, r.y + 54, r.w - 32, 20}, 12.5f, C::textMuted);
    const Rect bar{r.x + 16, r.y + 90, r.w - 32, 4};
    m_c->fillRoundRect(bar, 2, C::sliderTrack);
    if (m_plugin.percent) m_c->fillRoundRect({bar.x, bar.y, std::max(4.0f, bar.w * static_cast<float>(m_plugin.percent) / 100), bar.h}, 2, C::accent);
    button("plugin.cancel", "Cancel", {r.right() - 16 - 86, r.bottom() - 40, 86, 30}, [this] { stopPlugin(); }, false, {}, m_plugin.stopping ? "It was told to stop" : "");
    m_painter.place(1, 0);
}

// The part of Preferences that no switch can hold: where they are looked for, and what was found.
float Editor::drawPluginPage(float x, float y, float w) {
    const std::string own = setting("plugins.folder");
    const bool on = turnedOn("plugins.extra");
    m_c->fillRoundRect({x, y, w - 100, 30}, 5, ControlInk::field);
    text(own.empty() ? "No folder was chosen" : own, {x + 10, y, w - 120, 30}, 12, on && !own.empty() ? C::text : C::textFaint);
    button("plugins.choose", "Choose\u2026", {x + w - 90, y, 90, 30}, [this] { if (const std::string f = m_host.openFolder(); !f.empty()) { m_settings["plugins.folder"] = f; m_settings["plugins.extra"] = "1"; remind(); lookForPlugins(true); } });
    y += 44;
    std::size_t off = 0;
    for (const Json& p : m_plugins.asArray()) off += p.contains("why");
    const std::size_t n = m_plugins.size();
    text(n ? std::to_string(n) + (n == 1 ? " filter was found" : " filters were found") + (off ? ", and " + std::to_string(off) + " of them cannot run here" : "") + ". They are at the end of the Filter menu." : "No plug-ins were found.", {x, y, w - 130, 30}, 12.5f, C::text);
    button("plugins.search", "Search Again", {x + w - 116, y, 116, 30}, [this] { lookForPlugins(true); });
    y += 42;
    text("Filters made for Photoshop, .8bf, 64-bit. Also looked for in the Plug-ins folder beside the program,", {x, y, w, 18}, 11.5f, C::textFaint);
    text("and in the one that plug-in makers share. Each runs apart: if one falls, your picture does not.", {x, y + 18, w, 18}, 11.5f, C::textFaint);
    return y + 40;
}

}  // namespace foto
