// FilmDraft Pro 2027 - effect presets: an effect with its settings and keyframes, or everything a clip carries, kept under a
// name. They are files of their own beside the settings and stand in the Effects panel under Presets.
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;
namespace fs = std::filesystem;

namespace {
fs::path pathOf(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string textOf(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
constexpr unsigned kPicture = 1 | 2 | 4, kSound = 16 | 32;
std::optional<Json> readPreset(const std::string& file) {
    std::ifstream in(pathOf(file), std::ios::binary);
    const std::string s((std::istreambuf_iterator<char>(in)), {});
    auto j = Json::parse(s);
    if (!j || !j.value().isObject() || !j.value().at("clip").isObject()) return std::nullopt;
    return j.value();
}
}  // namespace

const std::vector<Editor::EffectPreset>& Editor::effectPresets() {
    const fs::path dir = pathOf(m_host.settingsDir()) / "Effect Presets";
    std::error_code ec;
    const auto when = fs::last_write_time(dir, ec);
    if (ec) return m_effectPresets;
    if (m_effectPresetsAt == when) return m_effectPresets;
    m_effectPresetsAt = when;
    m_effectPresets.clear();
    for (const auto& f : fs::directory_iterator(dir, ec))
        if (f.path().extension() == ".fdfx")
            if (const auto j = readPreset(textOf(f.path()))) m_effectPresets.push_back({textOf(f.path()), textOf(f.path().stem()), j->at("about").isString() ? j->at("about").asString() : "", j->at("sound").isBool() && j->at("sound").asBool()});
    std::ranges::sort(m_effectPresets, {}, &EffectPreset::name);
    return m_effectPresets;
}

// One effect of the clip, or 0 for all it carries.
void Editor::askEffectPreset(qd_id clip, qd_id effect, const std::string& name) {
    Dialog d;
    d.kind = "effect-preset";
    d.w = 420, d.h = 236;
    d.text["name"] = name;
    d.text["about"] = "";
    d.text["clip"] = std::to_string(clip), d.text["effect"] = std::to_string(effect);
    d.choice["type"] = 0;
    m_dialog = d;
    m_host.invalidate();
}

void Editor::paintEffectPresetDialog(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Save Preset");
    const float x = card.x + 16, fx = card.x + 120, fw = card.right() - 16 - fx;
    float y = card.y + 55;
    text("Name", {x, y + 5, 98, 14}, 12, C::textMuted);
    textField("dlg:name", {fx, y, fw, 24}, d.text["name"]);
    y += 34;
    text("Type", {x, y + 5, 98, 14}, 12, C::textMuted);
    choiceField("dlg:type", {fx, y, fw, 24}, {"Scale", "Anchor to In Point", "Anchor to Out Point"}, d.choice["type"]);
    y += 34;
    text("Description", {x, y + 5, 98, 14}, 12, C::textMuted);
    textField("dlg:about", {fx, y, fw, 24}, d.text["about"]);
    const auto accept = [this] {
        const Dialog got = *m_dialog;
        std::string name = got.text.at("name");
        std::erase_if(name, [](char c) { return std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos || static_cast<unsigned char>(c) < 32; });
        if (name.empty()) return;
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
        const qd_id clip = std::strtoull(got.text.at("clip").c_str(), nullptr, 10), fx = std::strtoull(got.text.at("effect").c_str(), nullptr, 10);
        bool picture = true;
        for (const ClipView& c : m_clips)
            if (c.id == clip) picture = m_tracks[c.track].video;
        const auto look = Json::parse(qd_clip_look_json(m_project, m_seq, clip, fx, picture ? kPicture : kSound));
        if (!look) return (void)m_host.ask("Save Preset", qd_last_error(), 1);
        Json j = Json::object();
        j["type"] = "filmdraft-effect-preset";
        j["about"] = got.text.at("about");
        j["times"] = got.choice.at("type");
        j["sound"] = !picture;
        j["what"] = fx ? int(picture ? 4 : 32) : int(picture ? kPicture : kSound);
        j["clip"] = look.value();
        const fs::path dir = pathOf(m_host.settingsDir()) / "Effect Presets";
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (!writeOwned(textOf(dir / pathOf(name + ".fdfx")), j.dump(1), "the effect preset")) return;
        m_effectPresetsAt = {};
        m_fxOpen.insert("Presets");
        say(shownText("The preset is in Effects, under Presets"));
    };
    d.primary = accept;
    const float by = card.bottom() - 37, ow = buttonWidth("OK", 53, 700), cw = buttonWidth("Cancel", 59, 700);
    dialogButton("dlg:cancel", {card.right() - 16 - cw, by, cw, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
    dialogButton("dlg:ok", {card.right() - 24 - cw - ow, by, ow, 24}, "OK", true, accept);
}

void Editor::presetFile(const std::string& what, const std::string& file) {
    std::error_code ec;
    const fs::path home = pathOf(m_host.settingsDir()) / "Effect Presets";
    if (what == "delete") {
        if (m_host.ask("Delete", "Delete the preset \"" + textOf(pathOf(file).stem()) + "\"?", 2) != 0) return;
        fs::remove(pathOf(file), ec);
    } else if (what == "export") {
        const std::string to = m_host.saveFile("Export Presets", {{"Effect presets", "*.fdfx"}}, "fdfx", textOf(pathOf(file).filename()));
        if (!to.empty()) fs::copy_file(pathOf(file), pathOf(to), fs::copy_options::overwrite_existing, ec);
    } else {
        fs::create_directories(home, ec);
        for (const std::string& f : m_host.openFiles("Import Presets", {{"Effect presets", "*.fdfx"}}, true)) {
            if (!readPreset(f)) m_host.ask("Import Presets", textOf(pathOf(f).filename()) + ":\n" + shownText("The preset could not be read"), 1);
            else fs::copy_file(pathOf(f), home / pathOf(f).filename(), fs::copy_options::overwrite_existing, ec);
        }
    }
    if (ec) m_host.ask("Presets", ec.message(), 1);
    m_effectPresetsAt = {};
    m_host.invalidate();
}

bool Editor::applyEffectPreset(const std::string& file, const std::vector<qd_id>& clips) {
    const auto j = readPreset(file);
    if (!j) return m_host.ask("Effects", shownText("The preset could not be read"), 1), false;
    const bool sound = j->at("sound").isBool() && j->at("sound").asBool();
    std::vector<qd_id> to;
    for (const ClipView& c : m_clips)
        if (std::ranges::find(clips, c.id) != clips.end() && c.track < m_tracks.size() && m_tracks[c.track].video != sound) to.push_back(c.id);
    if (to.empty()) return say(shownText(sound ? "This preset is for sound: select a sound clip" : "This preset is for the picture: select a video clip")), false;
    const int times = int(j->at("times").asInt());
    const unsigned what = unsigned(j->at("what").asInt()) | (times == 0 ? 64u : times == 2 ? 128u : 0u);
    if (qd_clips_apply_look(m_project, m_seq, j->at("clip").dump(0).c_str(), to.data(), int(to.size()), what) != 1) return m_host.ask("Effects", qd_last_error(), 1), false;
    edited();
    return true;
}

}  // namespace fd
