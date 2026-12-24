// FilmDraft Pro 2027 - dialogs drawn in the window from their boards: New Project (NewProject), New Sequence
// (NewSequence), Preferences (Preferences, Prefs-*). The window behind is dimmed and takes no input while one is
// open. Text fields, checkboxes and dropdowns are drawn as on the boards (C-Field, C-Toggle).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <filesystem>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;
namespace fs = std::filesystem;

namespace {
fs::path u8p(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string u8s(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
// UTF-8 helpers for the caret (it moves by code points).
std::size_t prevCp(const std::string& s, std::size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}
std::size_t nextCp(const std::string& s, std::size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}
std::string utf8(std::uint32_t cp) {
    std::string o;
    if (cp < 0x80) o += char(cp);
    else if (cp < 0x800) { o += char(0xC0 | (cp >> 6)); o += char(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
    else { o += char(0xF0 | (cp >> 18)); o += char(0x80 | ((cp >> 12) & 0x3F)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
    return o;
}

// The board's sequence presets (NewSequence, NewProject "Template"): name, frame size, rate.
struct SeqPreset {
    const char* name;
    int w, h, fpsNum, fpsDen;
};
const SeqPreset kPresets[] = {{"Documentary · 4K 25p", 3840, 2160, 25, 1},  {"Social · 9:16 1080p", 1080, 1920, 25, 1},
                              {"Social · 1:1 1080p", 1080, 1080, 25, 1},    {"Broadcast · HD 25i", 1920, 1080, 25, 1},
                              {"Cinema · DCI 4K 24p", 4096, 2160, 24, 1},   {"Custom", 1920, 1080, 25, 1}};
struct Rate {
    const char* label;
    int num, den;
};
const Rate kRates[] = {{"23.976 frames/second", 24000, 1001}, {"24.00 frames/second", 24, 1}, {"25.00 frames/second", 25, 1},
                       {"29.97 frames/second", 30000, 1001},  {"30.00 frames/second", 30, 1}, {"50.00 frames/second", 50, 1},
                       {"59.94 frames/second", 60000, 1001},  {"60.00 frames/second", 60, 1}};
int rateIndex(int num, int den) {
    for (int i = 0; i < int(std::size(kRates)); ++i)
        if (kRates[i].num == num && kRates[i].den == den) return i;
    return 2;
}
std::string aspect(int w, int h) {
    int a = w, b = h;
    while (b) { const int t = a % b; a = b; b = t; }
    if (a <= 0) return {};
    return std::to_string(w / a) + ":" + std::to_string(h / a);
}
}  // namespace

// ---------------------------------------------------------------- text input
bool Editor::character(std::uint32_t cp) {
    if (m_editId.empty() || !m_editText) return false;
    if (cp < 0x20 || cp == 0x7F) return true;  // control characters come as keys
    const std::string s = utf8(cp);
    m_editText->insert(std::min(m_caret, m_editText->size()), s);
    m_caret += s.size();
    m_host.invalidate();
    return true;
}

void Editor::textField(const std::string& id, const Rect& r, std::string& value, std::string_view placeholder) {
    // C-Field: #111111, radius 4, 1 px #FFFFFF14; the field being typed in has a 1.5 px amber ring.
    const bool editing = m_editId == id;
    m_c->fillRoundRect(r, 4, T(C::field));
    m_c->strokeRoundRect(r, 4, editing ? 1.5f : 1.f, T(editing ? C::accent : hot(id) ? C::pillRing : C::fieldRing));
    m_c->pushClip({r.x + 4, r.y, r.w - 8, r.h});
    if (value.empty() && !editing) text(placeholder, {r.x + 8, r.y + 5, r.w - 16, 14}, 12, C::textFaint);
    else ownText(value, {r.x + 8, r.y + 5, r.w - 16, 14}, 12, C::text);
    if (editing) {
        if (m_editText != &value) m_editText = &value;
        m_caret = std::min(m_caret, value.size());
        const float cx = r.x + 8 + measure(std::string_view(value).substr(0, m_caret), 12);
        m_c->fillRect({cx, r.y + 5, 1, 14}, T(C::accent));
    }
    m_c->popClip();
    auto& h = hit(r, id, Cursor::IBeam);
    h.down = [this, id, &value](const Mouse&) {
        m_editId = id;
        m_editText = &value;
        m_caret = value.size();
    };
}

namespace {
// What a scrub lands on: the field's own text moved by dx pixels at `step` per pixel, held inside min..max, written
// back with the number of decimals the field started with. Shift is fine (a tenth of the step), Ctrl or Alt is coarse
// (ten times). It is one rule for every numeric field in the program, not one per field.
std::string scrubbedValue(const std::string& start, float dx, double step, unsigned mods, double min, double max) {
    const double base = std::atof(start.c_str());
    const double k = (mods & ModShift) ? 0.1 : ((mods & (ModCtrl | ModAlt)) ? 10.0 : 1.0);
    const std::size_t dot = start.find('.');
    const int decimals = dot == std::string::npos ? 0 : int(start.size() - dot - 1);
    double v = base + double(dx) * step * k;
    if (decimals == 0) v = std::round(v);
    v = std::clamp(v, min, max);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}
}  // namespace

std::string scrubValueForTest(const std::string& start, float dx, double step, unsigned mods, double min, double max) {
    return scrubbedValue(start, dx, step, mods, min, max);
}

void Editor::numericField(const std::string& id, const Rect& r, std::string& value, double step, double min, double max,
                          std::function<void()> changed) {
    // A numeric field is a text field you can also scrub: press and drag left or right and the number moves. Pressing
    // and letting go still types - the scrub only starts once the pointer has moved - and a field being typed in never
    // scrubs. One rule, in one place, for every number in the program.
    textField(id, r, value);
    auto& h = hit(r, id, Cursor::SizeWE);
    auto scrubbing = std::make_shared<bool>(false);
    h.down = [this, id, &value, step, min, max, changed = std::move(changed), scrubbing](const Mouse& m) {
        if (m_editId == id) return;  // typing wins
        m_editId = id;
        m_editText = &value;
        m_caret = value.size();
        const std::string start = value;
        const float x0 = m.x;
        auto move = [this, id, &value, start, step, min, max, x0, changed, scrubbing](const Mouse& mm) {
            const float dx = mm.x - x0;
            if (!*scrubbing) {
                if (std::fabs(dx) < 3) return;  // a press that has not moved is a click to type
                *scrubbing = true;
                m_editId.clear();  // the drag takes over from typing
                m_editText = nullptr;
            }
            value = scrubbedValue(start, dx, step, mm.mods, min, max);
            if (changed) changed();
            m_host.invalidate();
        };
        auto up = [this, scrubbing](const Mouse&) {
            *scrubbing = false;
            m_host.invalidate();
        };
        startDrag(move, up, Cursor::SizeWE);
    };
}

void Editor::checkBox(const std::string& id, float x, float y, bool& value, std::string_view label, bool enabled,
                      std::function<void(bool)> changed) {
    // C-Toggle: 14 x 14, radius 3; on = amber with a dark check.
    const Rect box{x, y, 14, 14};
    if (value) {
        m_c->fillRoundRect(box, 3, T(enabled ? C::accent : C::controlRaised));
        icon("check", {x + 2, y + 2, 10, 10}, C::onAccent);
    } else {
        m_c->strokeRoundRect(box, 3, 1, T(enabled ? C::textMuted : C::textOff));
    }
    text(label, {x + 22, y, 400, 14}, 12, enabled ? C::text : C::textOff);
    if (!enabled) return;
    if (changed) hit({x, y - 3, 22 + measure(label, 12), 20}, id).down = [changed, v = value](const Mouse&) { changed(!v); };
    else hit({x, y - 3, 22 + measure(label, 12), 20}, id).down = [&value](const Mouse&) { value = !value; };
}

void Editor::choiceField(const std::string& id, const Rect& r, const std::vector<std::string>& options, int& value,
                         std::function<void(int)> changed) {
    m_c->fillRoundRect(r, 4, T(C::field));
    m_c->strokeRoundRect(r, 4, 1, T(hot(id) ? C::pillRing : C::fieldRing));
    const std::string shown = value >= 0 && value < int(options.size()) ? options[std::size_t(value)] : std::string();
    text(shown, {r.x + 8, r.y + 5, r.w - 30, 14}, 12, C::text);
    icon("chevron-down", {r.right() - 18, r.y + 7, 10, 10}, C::textMuted);
    // With `changed`, the choice is handed to it (the value may be a local of the paint); otherwise it is stored.
    int* target = changed ? nullptr : &value;
    hit(r, id).down = [this, r, options, target, cur = value, changed](const Mouse&) {
        std::vector<MenuItem> items;
        for (std::size_t i = 0; i < options.size(); ++i) {
            MenuItem it;
            it.label = options[i];
            it.command = std::to_string(i);
            it.checked = int(i) == cur;
            items.push_back(it);
        }
        const std::string c = menu(items, r.x, r.bottom() + 2);
        if (c.empty()) return;
        if (target) *target = std::stoi(c);
        if (changed) changed(std::stoi(c));
    };
}

bool Editor::dialogKey(int vk, unsigned mods) {
    if (!m_dialog && (m_editId.empty() || !m_editText)) return false;
    if (!m_editId.empty() && m_editText) {
        std::string& t = *m_editText;
        switch (vk) {
        case KeyLeft: m_caret = prevCp(t, m_caret); break;
        case KeyRight: m_caret = nextCp(t, m_caret); break;
        case KeyHome: m_caret = 0; break;
        case KeyEnd: m_caret = t.size(); break;
        case KeyBack:
            if (m_caret > 0) {
                const std::size_t a = prevCp(t, m_caret);
                t.erase(a, m_caret - a);
                m_caret = a;
            }
            break;
        case KeyDelete:
            if (m_caret < t.size()) t.erase(m_caret, nextCp(t, m_caret) - m_caret);
            break;
        case 'A':
            if (mods & ModCtrl) { t.clear(); m_caret = 0; }
            break;
        default: break;
        }
    }
    if (!m_dialog && m_typing && m_editId == m_typing->id && (vk == KeyEnter || vk == KeyTab)) {
        commitTyping();
        m_host.invalidate();
        return true;
    }
    if (m_dialog && m_dialog->kind == "work") {  // nothing but Escape means anything on it
        if (vk == KeyEscape) cancelWork();
        return true;
    }
    if (vk == KeyEscape) {
        m_typing.reset();
        if (!m_editId.empty()) { m_editId.clear(); m_editText = nullptr; }
        else {
            if (m_dialog && m_dialog->kind == "title-edit") commitTitleText();  // the words typed are kept
            m_dialog.reset();
        }
    } else if (vk == KeyEnter) {
        if (m_dialog) acceptDialog();
        else { m_editId.clear(); m_editText = nullptr; }
    } else if (vk == KeyTab) {
        m_editId.clear();
        m_editText = nullptr;
    }
    m_host.invalidate();
    return true;  // a dialog takes every key while it is open
}

void Editor::dialogButton(const std::string& id, const Rect& r, std::string_view label, bool primary, std::function<void()> action) {
    // C-Button: 24 high, radius 12; primary amber with #1C1206 semibold, secondary #2C2C2C.
    const bool h = hot(id);
    m_c->fillRoundRect(r, 12, T(primary ? (h ? rgb(0xF5B366) : C::accent) : (h ? C::controlRaised : C::control)));
    text(label, r, 12, primary ? C::onAccent : C::textStrong, primary ? 600 : 400, 1);
    auto& target = hit(r, id);
    target.round = r.h / 2;
    target.down = [action = std::move(action)](const Mouse&) { if (action) action(); };
}

Rect Editor::dialogFrame(const Rect& card, const std::string& title) {
    // The card: #1E1E1E, radius 6; a 41 px title bar and a 49 px footer, each with a 1 px #FFFFFF14 line.
    m_c->fillRoundRect(card, 6, T(C::panel));
    m_c->strokeRoundRect(card, 6, 1, T(C::panelRing));
    text(title, {card.x + 16, card.y + 12, card.w - 32, 16}, 13, C::textStrong, 600);
    m_c->fillRect({card.x, card.y + 40, card.w, 1}, T(C::fieldRing));
    m_c->fillRect({card.x, card.bottom() - 49, card.w, 1}, T(C::fieldRing));
    return {card.x, card.y + 41, card.w, card.h - 90};
}

std::vector<std::string> sequencePresetNames() {
    std::vector<std::string> out;
    for (const auto& p : kPresets) out.push_back(p.name);
    return out;
}

void Editor::openDialog(const std::string& kind) {
    Dialog d;
    d.kind = kind;
    d.openedAt = std::chrono::steady_clock::now();  // the dialog fades in over motion::openMs
    animatingFor(motion::openMs);
    if (kind == "new-project") {
        d.w = 560;
        d.h = 550;
        d.text["name"] = "Untitled";
        d.text["location"] = u8s(u8p(m_host.documentsDir()) / "FilmDraft Pro");
        d.choice["template"] = 0;
        for (std::size_t i = 0; i < std::size(kPresets); ++i)
            if (prefString("General", "Default sequence preset", "") == kPresets[i].name) d.choice["template"] = int(i);
        d.choice["renderer"] = 0;
        d.choice["display"] = 0;
        d.choice["audio"] = 0;
        d.choice["proxy"] = 0;
        d.flag["proxies"] = false;
    } else if (kind == "new-sequence") {
        d.w = 820;
        d.h = 581;
        // Preferences > General > Default sequence preset
        int first = 0;
        const std::string want = prefString("General", "Default sequence preset", kPresets[0].name);
        for (std::size_t i = 0; i < std::size(kPresets); ++i)
            if (want == kPresets[i].name) first = int(i);
        const SeqPreset& p0 = kPresets[std::size_t(first)];
        d.choice["preset"] = first;
        d.text["width"] = std::to_string(p0.w);
        d.text["height"] = std::to_string(p0.h);
        d.choice["rate"] = rateIndex(p0.fpsNum, p0.fpsDen);
        d.choice["aspect"] = 0;
        d.choice["fields"] = 0;
        d.choice["colour"] = 0;
        d.choice["rate-display"] = 0;
        d.choice["sample"] = 0;
        d.choice["preview"] = 0;
        const int n = m_project ? 1 + int(Json::parse(qd_project_info_json(m_project)).value().at("sequences").size()) : 1;
        d.text["name"] = std::string("Sequence ") + (n < 10 ? "0" : "") + std::to_string(n);
        d.flag["bitdepth"] = false;
        d.flag["quality"] = false;
    } else if (kind == "preferences") {
        d.w = 820;
        d.h = 610;
        d.page = "Appearance";
        loadPrefs();
        m_prefsBefore = m_prefs;
    }
    m_dialog = d;
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
}

void Editor::paintDialog(float w, float h) {
    // The Button Editor lives in this layer, not inside the monitor that opens it: drawn after every panel, outside
    // their clips, so it is free to be its own size and to overlap whatever it needs to.
    if (m_btnEdit.open) paintButtonEditor(w, h);
    if (!m_dialog) return;
    if (m_dialog->kind == "palette") {  // the palette dims only below the header (board CommandPalette)
        paintPalette(w, h);
        return;
    }
    // Everything behind is dimmed and takes no input.
    m_c->fillRect({0, 0, w, h}, rgba(0x000000A6));
    hit({0, 0, w, h}, "dlg:modal").down = [](const Mouse&) {};
    if (m_dialog->kind == "shortcuts") {  // the board is 1520 x 860: smaller windows draw it smaller
        m_dialog->w = std::min(1520.f, w - 40);
        m_dialog->h = std::round(m_dialog->w * 860 / 1520);
    }
    const Rect card{std::round((w - m_dialog->w) / 2), std::round((h - m_dialog->h) / 2), m_dialog->w, m_dialog->h};
    if (m_dialog->kind == "new-project") paintNewProject(card);
    else if (m_dialog->kind == "new-sequence") paintNewSequence(card);
    else if (m_dialog->kind == "preferences") paintPreferences(card);
    else if (m_dialog->kind == "shortcuts") paintShortcuts(card);
    else if (m_dialog->kind == "link-media") paintLinkMedia(card);
    else if (m_dialog->kind == "crash") paintCrashRecovery(card);
    else if (m_dialog->kind == "title-edit") paintTitleEdit(card);
    else if (m_dialog->kind == "speed" || m_dialog->kind == "gain" || m_dialog->kind == "nest" || m_dialog->kind == "proxies" ||
             m_dialog->kind == "export-frame")
        paintClipDialog(card);
    else if (m_dialog->kind == "work") paintWork(card);
    else if (m_dialog->kind == "add-tracks") {
        Dialog& d = *m_dialog;
        const Rect body = dialogFrame(card, "Add Tracks");
        text("Video tracks", {body.x + 16, body.y + 18, 130, 14}, 12, C::textMuted);
        textField("at:video", {body.x + 150, body.y + 12, 70, 24}, d.text["video"]);
        text("Audio tracks", {body.x + 16, body.y + 50, 130, 14}, 12, C::textMuted);
        textField("at:audio", {body.x + 150, body.y + 44, 70, 24}, d.text["audio"]);
        const float by = card.bottom() - 37;
        dialogButton("at:cancel", {card.right() - 120, by, 59, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
        d.primary = [this] { acceptDialog(); };
        dialogButton("at:ok", {card.right() - 54, by, 38, 24}, "OK", true, [this] { acceptDialog(); });
    }
    else if (m_dialog->kind == "delete-tracks") {
        Dialog& d = *m_dialog;
        const Rect body = dialogFrame(card, "Delete Tracks");
        checkBox("dt:video", body.x + 16, body.y + 16, d.flag["video"], "All empty video tracks");
        checkBox("dt:audio", body.x + 16, body.y + 44, d.flag["audio"], "All empty audio tracks");
        const float by = card.bottom() - 37;
        dialogButton("dt:cancel", {card.right() - 120, by, 59, 24}, "Cancel", false, [this] { m_dialog.reset(); });
        d.primary = [this] { acceptDialog(); };
        dialogButton("dt:ok", {card.right() - 54, by, 38, 24}, "OK", true, [this] { acceptDialog(); });
    }
    else if (m_dialog->kind == "edit-text") {
        Dialog& d = *m_dialog;
        const Rect body = dialogFrame(card, d.title);
        textField("et:value", {body.x + 16, body.y + 16, body.w - 32, 24}, d.text["value"]);
        const float by = card.bottom() - 37;
        dialogButton("et:cancel", {card.right() - 120, by, 59, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
        d.primary = [this] { acceptDialog(); };
        dialogButton("et:ok", {card.right() - 54, by, 38, 24}, "OK", true, [this] { acceptDialog(); });
    }
}

// Sequence > Make Subsequence: a new sequence holding the open sequence's marked range as one nested clip, with the
// same frame size and rate. Premiere's rule: there is no subsequence until an in and an out are marked.
void Editor::makeSubsequence() {
    if (!m_project || m_seq == 0) return;
    if (m_in < 0 || m_out <= m_in) return;
    const qd_id source = m_seq;
    const double in = m_in;
    const std::string req = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(source) + "\"}}";
    const auto r = Json::parse(qd_bridge_call(m_project, req.c_str(), "project.read"));
    if (!r || !r.value().at("result").isObject()) return;
    const Json& tl = r.value().at("result");
    const int w = int(tl.at("width").asNumber(1920)), h = int(tl.at("height").asNumber(1080));
    const double fps = tl.at("fps").asNumber(25.0);
    const std::string name = (tl.at("name").isString() ? tl.at("name").asString() : std::string("Sequence")) + " Subsequence";
    const double full = qd_sequence_duration(m_project, source);
    if (!(full > in)) return;
    const double span = std::min(m_out - in, full - in);
    createSequence(name, w, h, int(std::llround(fps * 1000)), 1000);
    if (m_seq == source) return;  // the new sequence did not open, so there is nothing to fill
    // The parse result is held in a named variable on purpose: iterating a temporary's array reads freed memory.
    qd_id v1 = 0;
    const auto tracksJson = Json::parse(qd_sequence_tracks_json(m_project, m_seq));
    if (tracksJson && tracksJson.value().isArray())
        for (const Json& t : tracksJson.value().asArray())
            if (v1 == 0 && t.at("kind").asString() == "video") {
                const Json& id = t.at("id");
                v1 = id.isString() ? std::strtoull(id.asString().c_str(), nullptr, 10) : qd_id(id.asNumber());
            }
    if (v1 == 0) return;
    const qd_id nested = qd_clip_add_nested(m_project, m_seq, v1, source, 0.0);
    if (!nested) return;
    // Trim the head away (that sets the nested clip's in-point), slide it to 0, then cut the tail: the clip is the
    // marked range and it starts where the new sequence starts.
    if (!qd_clip_trim(m_project, m_seq, nested, in, full - in)) return;
    if (!qd_clip_move(m_project, m_seq, nested, 0.0, 0)) return;
    if (!qd_clip_trim(m_project, m_seq, nested, 0.0, span)) return;
    m_selected = {nested};
    edited();
}

// Sequence > Add Tracks: the two numbers Premiere asks for, and nothing else.
// ---------------------------------------------------------------- an export or a render while it runs
// Premiere's: a card with the name, how far it is, about how long is left, and Cancel (Escape does the same).
void Editor::beginWork(const std::string& title, const std::string& what) {
    m_work = {title, what, std::chrono::steady_clock::now(), false, false};
    Dialog d;
    d.kind = "work";
    d.w = 420;
    d.h = 186;
    d.openedAt = std::chrono::steady_clock::now();
    m_dialog = d;
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
}

void Editor::cancelWork() {
    if (!m_project || m_work.cancelled || (!m_exporting && !m_rendering)) return;
    m_work.cancelled = true;
    sendCancel();
    m_host.invalidate();
}

void Editor::sendCancel() {
    if (!m_work.cancelled || !m_project) return;
    if (m_exporting) qd_export_cancel(m_project);
    if (m_rendering) qd_render_previews_cancel(m_project);
}

Editor::WorkEnd Editor::endWork() {
    if (m_dialog && m_dialog->kind == "work") m_dialog.reset();
    const bool cancelled = m_work.cancelled, quit = m_work.thenQuit;
    if (cancelled) logEvent(m_work.title + " cancelled", m_work.what);
    m_work = {};
    if (quit) m_host.quit();
    return quit ? WorkEnd::Quitting : cancelled ? WorkEnd::Cancelled : WorkEnd::Finished;
}

bool Editor::mayStopWork() {
    if (!m_exporting && !m_rendering) return true;
    if (m_work.thenQuit) return false;  // it is on its way
    const std::string what = m_exporting ? "An export is still running. Stop it and quit?" : "A render is still running. Stop it and quit?";
    if (m_host.ask("FilmDraft Pro", what, 2, {"Stop and Quit", "Keep Going"}) != 0) return false;
    if (!m_exporting && !m_rendering) return true;  // it finished while the question was up
    m_work.thenQuit = true;
    cancelWork();
    return false;
}

void Editor::paintWork(const Rect& card) {
    const Rect body = dialogFrame(card, m_work.title);
    const float done = std::clamp(m_exporting ? float(m_exportProgress) : float(m_renderProgress), 0.f, 1.f);
    text(m_work.what, {body.x + 16, body.y + 16, body.w - 32, 16}, 13, C::textStrong);
    const Rect bar{body.x + 16, body.y + 44, body.w - 32, 6};
    m_c->fillRoundRect(bar, 3, T(C::sliderTrack));
    if (done > 0) m_c->fillRoundRect({bar.x, bar.y, std::max(6.f, bar.w * done), bar.h}, 3, T(C::accent));
    text(std::to_string(int(done * 100)) + " %", {bar.x, bar.bottom() + 10, 80, 14}, 12, C::text);
    // The time left once there is enough behind it to say something true.
    const double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_work.since).count();
    std::string left;
    if (m_work.cancelled) left = shownText("Stopping…");
    else if (done > 0.02f && spent > 2) {
        const int s = int(std::lround(spent / done * (1 - done)));
        char clock[32];
        std::snprintf(clock, sizeof clock, "%d:%02d", s / 60, s % 60);
        left = shownText("Time left") + "  " + clock;
    }
    text(left, {bar.right() - 220, bar.bottom() + 10, 220, 14}, 12, C::textMuted, 400, 2);
    if (!m_work.cancelled) {
        const float bw = std::max(64.f, measure("Cancel", 12, 600) + 28);
        dialogButton("work:cancel", {card.right() - 16 - bw, card.bottom() - 37, bw, 24}, "Cancel", false, [this] { cancelWork(); });
    }
}

void Editor::askAddTracks() {
    Dialog d;
    d.kind = "add-tracks";
    d.w = 300;
    d.h = 182;
    d.title = "Add Tracks";
    d.text["video"] = "1";
    d.text["audio"] = "1";
    m_dialog = d;
    m_editId = "at:video";
    m_editText = nullptr;
    m_caret = 1;
    m_host.invalidate();
}

void Editor::acceptAddTracks() {
    if (!m_dialog || !m_project) return;
    const int video = std::clamp(std::atoi(m_dialog->text["video"].c_str()), 0, 32);
    const int audio = std::clamp(std::atoi(m_dialog->text["audio"].c_str()), 0, 32);
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (video == 0 && audio == 0) return;
    for (int i = 0; i < video; ++i) addTrack(m_seq, true);
    for (int i = 0; i < audio; ++i) addTrack(m_seq, false);
    edited();
}

void Editor::askText(const std::string& title, const std::string& value, std::function<void(const std::string&)> done) {
    Dialog d;
    d.kind = "edit-text";
    d.w = 440;
    d.h = 162;
    d.title = title;
    d.text["value"] = value;
    d.onText = std::move(done);
    m_dialog = d;
    m_editId = "et:value";  // typing goes straight into the field
    m_editText = nullptr;
    m_caret = value.size();
    m_host.invalidate();
}

// ---------------------------------------------------------------- New Project (board NewProject)
void Editor::paintNewProject(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "New Project");
    const float lx = card.x + 16, fx = card.x + 134, fw = card.w - 150;
    float y = card.y + 55;
    auto label = [&](const char* s) { text(s, {lx, y + 5, 110, 14}, 12, C::textMuted); };
    auto section = [&](const char* s) {
        text(s, {lx, y + 2, 200, 13}, 11, C::textFaint, 600);
        y += 28;
    };
    label("Name");
    textField("np:name", {fx, y, fw, 24}, d.text["name"]);
    y += 32;
    label("Location");
    textField("np:location", {fx, y, fw - 75, 24}, d.text["location"]);
    dialogButton("np:browse", {fx + fw - 69, y, 69, 24}, "Browse…", false, [this] {
        const std::string f = m_host.chooseFolder("Project location", m_dialog->text["location"]);
        if (!f.empty()) m_dialog->text["location"] = f;
    });
    y += 39;
    section("GENERAL");
    std::vector<std::string> templates;
    for (const auto& p : kPresets) templates.push_back(p.name);
    label("Template");
    choiceField("np:template", {fx, y, fw, 24}, templates, d.choice["template"]);
    y += 32;
    std::string gpu = "CPU";
    if (auto g = Json::parse(qd_gpu_list_json()); g && g.value().isArray() && g.value().size() > 0)
        gpu = "GPU acceleration (" + g.value().asArray()[0].at("name").asString() + ")";
    label("Renderer");
    choiceField("np:renderer", {fx, y, fw, 24}, {gpu, "Software only"}, d.choice["renderer"]);
    y += 32;
    label("Display format");
    choiceField("np:display", {fx, y, fw, 24}, {"Timecode", "Frames", "Feet + Frames"}, d.choice["display"]);
    y += 32;
    label("Audio display");
    choiceField("np:audio", {fx, y, fw, 24}, {"Audio samples", "Milliseconds"}, d.choice["audio"]);
    y += 34;
    section("SCRATCH DISKS");
    label("Captured video");
    choiceField("np:capture", {fx, y, fw, 24}, {"Same as project"}, d.choice["capture"]);
    y += 32;
    label("Previews");
    choiceField("np:previews", {fx, y, fw, 24}, {"Same as project"}, d.choice["previews"]);
    y += 32;
    label("Auto save");
    choiceField("np:autosave", {fx, y, fw, 24}, {u8s(u8p(m_host.documentsDir()) / "FilmDraft Pro" / "Auto Save")}, d.choice["autosave"]);
    y += 34;
    section("INGEST");
    std::vector<std::string> proxies;
    if (auto pj = Json::parse(qd_proxy_presets_json()); pj && pj.value().isArray())
        for (const auto& p : pj.value().asArray()) {
            proxies.push_back(p.at("name").asString());
        }
    checkBox("np:proxies", lx, y + 5, d.flag["proxies"], "Make proxies on import");
    if (!proxies.empty()) choiceField("np:proxy", {card.right() - 236, y, 220, 24}, proxies, d.choice["proxy"]);
    y += 31;
    bool transcribe = false;
    checkBox("np:transcribe", lx, y + 5, transcribe, "Transcribe speech in the background", false);
    // Footer.
    const float by = card.bottom() - 36;
    bool newWindow = false;
    checkBox("np:window", lx, by + 5, newWindow, "Open in a new window", false);
    dialogButton("np:cancel", {card.right() - 141, by, 59, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); });
    d.primary = [this] { acceptDialog(); };
    dialogButton("np:create", {card.right() - 75, by, 59, 24}, "Create", true, [this] { acceptDialog(); });
}

void Editor::acceptNewProject() {
    std::vector<std::string> proxyIds;
    if (auto pj = Json::parse(qd_proxy_presets_json()); pj && pj.value().isArray())
        for (const auto& p : pj.value().asArray()) proxyIds.push_back(p.at("id").asString());
    Dialog dd = *m_dialog;
    std::string name = dd.text["name"];
    if (name.empty()) name = "Untitled";
    const fs::path dir = u8p(dd.text["location"]);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string path = u8s(dir / (name + ".fdproj"));
    if (fs::exists(u8p(path), ec) &&
        m_host.ask("New Project", "A project called \"" + name + "\" is already there. Replace it?", 2) != 0)
        return;
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (!canClose()) return;
    const SeqPreset& p = kPresets[std::size_t(std::clamp(dd.choice["template"], 0, int(std::size(kPresets)) - 1))];
    // A project of its own with the template's sequence.
    closeSource();
    stopPlayback();
    if (m_project) qd_project_free(m_project);
    m_project = qd_project_new(name.c_str());
    m_seq = 0;
    m_home = false;
    m_selectedMedia = -1;
    createSequence("Sequence 01", p.w, p.h, p.fpsNum, p.fpsDen);
    qd_history_clear(m_project);
    if (dd.flag["proxies"] && !proxyIds.empty())
        qd_proxies_configure(m_project, u8s(dir / "Proxies").c_str(), proxyIds[std::size_t(std::clamp(dd.choice["proxy"], 0, int(proxyIds.size()) - 1))].c_str(), 1);
    m_projectName = name;
    if (m_seq) qd_project_set_active_sequence(m_project, m_seq);
    if (qd_project_save(m_project, path.c_str(), QD_DOC_MOVIE, 0) == 1) {
        m_projectPath = path;
        rememberRecent(path);
        m_dirty = false;
    }
    refresh();
}

void Editor::acceptNewSequence() {
    const Dialog dd = *m_dialog;
    const int w = std::atoi(dd.text.at("width").c_str()), h = std::atoi(dd.text.at("height").c_str());
    if (w < 16 || h < 16 || w > 16384 || h > 16384) {
        m_host.ask("New Sequence", "The frame size must be between 16 and 16384 pixels.", 1);
        return;
    }
    const Rate& r = kRates[std::size_t(std::clamp(dd.choice.at("rate"), 0, 7))];
    m_dialog.reset();
    m_editId.clear();
    if (!m_project && !newProject()) return;
    createSequence(dd.text.at("name").empty() ? "Sequence" : dd.text.at("name"), w, h, r.num, r.den);
}

void Editor::acceptDialog() {
    if (!m_dialog) return;
    const Step oneStep(*this);
    if (m_dialog->kind == "delete-tracks") {
        acceptDeleteTracks();
        return;
    }
    if (m_dialog->kind == "speed" || m_dialog->kind == "gain" || m_dialog->kind == "nest" || m_dialog->kind == "proxies" ||
        m_dialog->kind == "export-frame") {
        acceptClipDialog();
        return;
    }
    if (m_dialog->kind == "crash") {
        acceptCrashRecovery();
        return;
    }
    if (m_dialog->kind == "link-media") {
        locateLinkRow();
        return;
    }
    if (m_dialog->kind == "title-edit") {
        // Enter takes the words being typed and leaves the tool open (Escape closes it): the tool is where a title is
        // written, so taking the words must not throw the person out of it.
        commitTitleText();
        m_editId.clear();
        m_editText = nullptr;
        m_host.invalidate();
        return;
    }
    if (m_dialog->kind == "add-tracks") {
        acceptAddTracks();
        m_host.invalidate();
        return;
    }
    if (m_dialog->kind == "new-project") acceptNewProject();
    else if (m_dialog->kind == "new-sequence") acceptNewSequence();
    else if (m_dialog->kind == "shortcuts") {
        saveShortcuts();
        m_dialog.reset();
    } else if (m_dialog->kind == "preferences") {
        savePrefs();
        applyInterfaceFonts();  // Appearance > Interface font / Numbers font take effect at OK
        applyAccent();          // and so does the accent colour
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
    } else if (m_dialog->kind == "edit-text") {
        auto done = m_dialog->onText;
        const std::string v = m_dialog->text["value"];
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
        if (done) done(v);
    } else m_dialog.reset();
    m_host.invalidate();
}

void Editor::createSequence(const std::string& name, int w, int h, int fpsNum, int fpsDen) {
    if (!m_project) return;
    const qd_id seq = qd_sequence_add(m_project, name.c_str(), w, h, fpsNum, fpsDen);
    if (!seq) {
        m_host.ask("New Sequence", "The sequence was not made:\n" + std::string(qd_last_error()), 1);
        return;
    }
    if (Json::parse(qd_sequence_tracks_json(m_project, seq)).value().size() == 0) {
        for (int i = 0; i < 3; ++i) addTrack(seq, true);
        for (int i = 0; i < 3; ++i) addTrack(seq, false);
    }
    stopPlayback();
    m_seq = seq;
    m_position = 0;
    m_in = m_out = -1;
    m_selected.clear();
    m_dirty = true;
    refresh();
    startPlayback();
}

// ---------------------------------------------------------------- New Sequence (board NewSequence)
void Editor::paintNewSequence(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "New Sequence");
    // Tabs: Presets, Settings (shown), Tracks, VR Video.
    m_c->fillRect({card.x, card.y + 73, card.w, 1}, T(C::fieldRing));
    float tx = card.x + 22;
    for (const char* t : {"Presets", "Settings", "Tracks", "VR Video"}) {
        const bool on = std::string_view(t) == "Settings";
        const float w = measure(t, 12);
        text(t, {tx, card.y + 50, w + 2, 14}, 12, on ? C::textStrong : C::textMuted);
        if (on) m_c->fillRect({tx - 1, card.y + 70, w + 2, 2}, T(C::accent));
        tx += w + 22;
    }
    // Presets list (220 wide, a line on its right).
    m_c->fillRect({card.x + 220, card.y + 74, 1, card.h - 74 - 49}, T(C::fieldRing));
    float py = card.y + 84;
    for (int i = 0; i < int(std::size(kPresets)); ++i) {
        const bool on = d.choice["preset"] == i;
        const std::string id = "ns:preset:" + std::to_string(i);
        if (on) m_c->fillRoundRect({card.x + 8, py, 203, 26}, 3, T(C::accent));
        else if (hot(id)) m_c->fillRoundRect({card.x + 8, py, 203, 26}, 3, T(C::hoverFill));
        icon("sequence", {card.x + 16, py + 6, 14, 14}, on ? C::onAccent : C::textMuted);
        text(kPresets[i].name, {card.x + 39, py + 6, 170, 14}, 12, on ? C::onAccent : C::text);
        hit({card.x + 8, py, 203, 26}, id).down = [this, i](const Mouse&) {
            m_dialog->choice["preset"] = i;
            m_dialog->text["width"] = std::to_string(kPresets[i].w);
            m_dialog->text["height"] = std::to_string(kPresets[i].h);
            m_dialog->choice["rate"] = rateIndex(kPresets[i].fpsNum, kPresets[i].fpsDen);
        };
        py += 28;
    }
    // Settings.
    const float lx = card.x + 236, fx = card.x + 364, fw = card.w - 380;
    float y = card.y + 90;
    auto section = [&](const char* s) {
        text(s, {lx, y, 200, 13}, 11, C::textFaint, 600);
        y += 24;
    };
    auto label = [&](const char* s) { text(s, {lx, y + 4, 120, 14}, 12, C::textMuted); };
    section("VIDEO");
    label("Frame size");
    textField("ns:width", {fx, y, 70, 24}, d.text["width"]);
    text("×", {fx + 78, y + 4, 12, 14}, 12, C::text);
    textField("ns:height", {fx + 92, y, 70, 24}, d.text["height"]);
    const int fwv = std::atoi(d.text["width"].c_str()), fhv = std::atoi(d.text["height"].c_str());
    text(aspect(fwv, fhv), {fx + 170, y + 4, 80, 14}, 12, C::textFaint);
    y += 32;
    std::vector<std::string> rates;
    for (const auto& r : kRates) rates.push_back(r.label);
    label("Frame rate");
    choiceField("ns:rate", {fx, y, fw, 24}, rates, d.choice["rate"]);
    y += 32;
    label("Pixel aspect");
    choiceField("ns:aspect", {fx, y, fw, 24}, {"Square pixels (1.0)"}, d.choice["aspect"]);
    y += 32;
    label("Fields");
    choiceField("ns:fields", {fx, y, fw, 24}, {"No fields (progressive)"}, d.choice["fields"]);
    y += 32;
    label("Working colour");
    choiceField("ns:colour", {fx, y, fw, 24}, {"Rec. 709"}, d.choice["colour"]);
    y += 32;
    label("Display format");
    const std::string tcLabel = std::string(kRates[std::size_t(std::clamp(d.choice["rate"], 0, 7))].label).substr(0, 5) + " fps timecode";
    choiceField("ns:display", {fx, y, fw, 24}, {tcLabel}, d.choice["rate-display"]);
    y += 34;
    section("AUDIO");
    label("Sample rate");
    choiceField("ns:sample", {fx, y, fw, 24}, {"48000 Hz"}, d.choice["sample"]);
    y += 32;
    label("Display format");
    choiceField("ns:adisplay", {fx, y, fw, 24}, {"Audio samples", "Milliseconds"}, d.choice["adisplay"]);
    y += 34;
    section("PREVIEWS");
    label("Preview format");
    choiceField("ns:preview", {fx, y, fw, 24}, {"FilmDraft Pro render cache"}, d.choice["preview"]);
    y += 32;
    checkBox("ns:bitdepth", lx, y + 4, d.flag["bitdepth"], "Maximum bit depth", false);
    y += 30;
    checkBox("ns:quality", lx, y + 4, d.flag["quality"], "Maximum render quality", false);
    // Footer: the sequence's name, Save Preset…, Cancel, OK.
    const float by = card.bottom() - 37;
    text("Sequence name", {card.x + 16, by + 5, 110, 14}, 12, C::textMuted);
    textField("ns:name", {card.x + 134, by, 260, 24}, d.text["name"]);
    dialogButton("ns:cancel", {card.right() - 120, by, 59, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); });
    d.primary = [this] { acceptDialog(); };
    dialogButton("ns:ok", {card.right() - 54, by, 38, 24}, "OK", true, [this] { acceptDialog(); });
}

// ---------------------------------------------------------------- Preferences (board Preferences / Prefs-*)
void Editor::paintPreferences(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Preferences");
    const char* pages[] = {"General", "Appearance", "Audio", "Audio Hardware", "Auto Save", "Capture", "Collaboration", "Graphics",
                           "Labels", "Media", "Media Cache", "Memory", "Playback", "Timeline", "Trim", "Transcription"};
    m_c->fillRect({card.x + 190, card.y + 41, 1, card.h - 90}, T(C::fieldRing));
    float y = card.y + 51;
    for (const char* p : pages) {
        // Every page stays in the list. One that cannot change the program yet is greyed, cannot be opened, and says
        // why on hover (Editor::prefPageWhy); it opens by itself once one of its settings reaches something.
        const std::string why = prefPageWhy(p);
        const bool on = d.page == p && why.empty();
        const std::string id = std::string("pref:page:") + p;
        if (on) m_c->fillRoundRect({card.x + 8, y, 173, 26}, 3, T(C::control));
        else if (why.empty() && hot(id)) m_c->fillRoundRect({card.x + 8, y, 173, 26}, 3, T(C::hoverFill));
        text(p, {card.x + 18, y + 6, 160, 14}, 12, on ? C::textStrong : why.empty() ? C::textMuted : C::textOff);
        auto& h = hit({card.x + 8, y, 173, 26}, id);
        if (why.empty()) h.down = [this, page = std::string(p)](const Mouse&) { m_dialog->page = page; };
        else {
            h.tip = p;
            h.tipWhy = why;
        }
        y += 27;
    }
    paintPrefsPage(card, d.page);

    const float by = card.bottom() - 36;
    dialogButton("pref:help", {card.x + 16, by, 45, 24}, "Help", false, nullptr);
    dialogButton("pref:cancel", {card.right() - 120, by, 59, 24}, "Cancel", false, [this] {
        m_prefs = m_prefsBefore;  // what was changed on the pages is put back
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
    });
    d.primary = [this] { acceptDialog(); };
    dialogButton("pref:ok", {card.right() - 54, by, 38, 24}, "OK", true, [this] { acceptDialog(); });
}

}  // namespace fd
