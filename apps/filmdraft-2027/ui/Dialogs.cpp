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
// What a sequence is mixed to and what its sound tracks hold, as the engine names them and as they are read.
constexpr const char* kMixes[] = {"stereo", "5.1", "mono", "multichannel"};
constexpr const char* kTrackSounds[] = {"standard", "mono", "5.1", "adaptive"};
std::vector<std::string> mixLabels() { return {"Stereo", "5.1", "Mono", "Multichannel"}; }
std::vector<std::string> trackSoundLabels() { return {"Standard", "Mono", "5.1", "Adaptive"}; }
// The board's sequence presets (NewSequence, NewProject "Template"): name, frame size, rate.
struct SeqPreset {
    const char* name;
    int w, h, fpsNum, fpsDen;
};
const SeqPreset kPresets[] = {{"Documentary · 4K 25p", 3840, 2160, 25, 1},  {"Social · 9:16 1080p", 1080, 1920, 25, 1},
                              {"Social · 1:1 1080p", 1080, 1080, 25, 1},    {"Social · 4:5 1080p", 1080, 1350, 25, 1},
                              {"HD · 1080p 25", 1920, 1080, 25, 1},         {"HD · 1080p 29.97", 1920, 1080, 30000, 1001},
                              {"HD · 1080p 50", 1920, 1080, 50, 1},         {"HD · 720p 50", 1280, 720, 50, 1},
                              {"UHD · 2160p 23.976", 3840, 2160, 24000, 1001}, {"UHD · 2160p 50", 3840, 2160, 50, 1},
                              {"Broadcast · HD 25i", 1920, 1080, 25, 1},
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

// ---------------------------------------------------------------- fields
void Editor::textField(const std::string& id, const Rect& r, std::string& value, std::string_view placeholder) {
    const bool editing = m_editId == id;
    const ControlSize& z = controlSize(r.h);
    const Rect line{r.x + z.edge, r.y + (r.h - z.line) / 2, r.w - 2 * z.edge, z.line};
    fieldBox(id, r, editing);
    if (value.empty() && !editing) text(placeholder, line, z.font, ControlInk::hint);
    fieldLine(id, value, line, r, z.font, ControlInk::ink);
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
    if (m_editId == id) return;  // typing wins: the field takes the pointer
    auto& h = hit(r, id, Cursor::SizeWE);
    auto scrubbing = std::make_shared<bool>(false);
    h.down = [this, id, &value, step, min, max, changed = std::move(changed), scrubbing](const Mouse& m) {
        typeInto(id, value);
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
    const Rect box{x, y, 14, 14};
    const float on = m_flow.to(id + "/on", value ? 1.f : 0.f);
    {
        const Pressed press(*this, id, box);
        const Color ink = T(!enabled ? Ink(ControlInk::off) : lit(id, ControlInk::inkOver, ControlInk::ink));
        if (on < 1) {
            m_c->fillRoundRect(box, kSmall.boxRadius, T(ControlInk::field));
            m_c->strokeRoundRect(box, kSmall.boxRadius, kFieldBorder, ink);
        }
        if (on > 0) {
            m_c->pushMoved({.about = box, .opacity = on});
            m_c->fillRoundRect(box, kSmall.boxRadius, ink);
            icon("check", {x + 1.5f, y + 1.5f, 11, 11}, C::bar);
            m_c->popMoved();
        }
    }
    const float labelX = kSmall.box + kSmall.boxGap;
    text(label, {x + labelX, y, 400, 14}, kSmall.font, enabled ? lit(id, ControlInk::inkOver, ControlInk::ink) : Ink(C::textOff));
    if (!enabled) return;
    auto& h = hit({x, y - 5, labelX + measure(label, 12), kSmall.height}, id);
    h.gives = true;
    if (changed) h.down = [changed, v = value](const Mouse&) { changed(!v); };
    else h.down = [&value](const Mouse&) { value = !value; };
}

void Editor::choiceField(const std::string& id, const Rect& r, const std::vector<std::string>& options, int& value,
                         std::function<void(int)> changed) {
    // A picker: filled, with no line round it, its arrow in the colour of its words.
    const std::string shown = value >= 0 && value < int(options.size()) ? options[std::size_t(value)] : std::string();
    // With `changed`, the choice is handed to it (the value may be a local of the paint); otherwise it is stored.
    int* target = changed ? nullptr : &value;
    picker(id, r, shown).down = [this, r, options, target, cur = value, changed](const Mouse&) {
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
    if (m_typing && m_editId == m_typing->id && m_typing->rate <= 0 && (vk == KeyUp || vk == KeyDown)) {  // a step up or down, seen at once
        char* end = nullptr;
        const double now = std::strtod(m_typing->text.c_str(), &end);
        if (end == m_typing->text.c_str() || !std::isfinite(now)) return true;
        const double step = mods & ModShift ? 10 : mods & ModCtrl ? 0.1 : 1;
        const double to = std::clamp(now + (vk == KeyUp ? step : -step), m_typing->lo, m_typing->hi);
        char s[32];
        std::snprintf(s, sizeof s, "%.10g", std::round(to * 100) / 100);
        m_typing->text = s;
        const auto set = m_typing->set;
        beginStep();
        set(to);
        endStep();
        if (m_typing) typeInto(m_typing->id, m_typing->text);
        return true;
    }
    if (fieldKey(vk, mods)) return true;
    if (m_dialog && keyedKey(vk, mods)) return true;
    if (m_typing && m_editId == m_typing->id && (vk == KeyEnter || vk == KeyTab)) {
        const std::string from = m_typing->id;
        commitTyping();
        if (vk == KeyTab) {  // on to the number after it, or before it with Shift, in the same panel
            const auto kind = [](const std::string& id) { return id.substr(0, id.find(':') + 1); };
            std::vector<const Hit*> row;
            std::size_t here = 0;
            for (const Hit& h : m_hits) {
                if (h.id == from && (row.empty() || row.back()->id != from)) here = row.size();
                if (h.id == from ? row.empty() || row.back()->id != from : h.number && kind(h.id) == kind(from)) row.push_back(&h);
            }
            if (row.size() > 1)
                if (const auto type = row[(here + (mods & ModShift ? row.size() - 1 : 1)) % row.size()]->dbl) type(m_mouse);
        }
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
            if (m_dialog && m_dialog->kind == "colour") return closeColourPicker(false), true;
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

// Three kinds, told apart at a glance: the answer a dialog waits for is filled, the way out of it is only its outline, and
// a button that does something on the way (Browse, Help, Reset) is a low box like the fields beside it.
void Editor::dialogButton(const std::string& id, const Rect& r, std::string_view label, bool primary, std::function<void()> action) {
    const bool leaves = !primary && (id.find(":cancel") != std::string::npos || id == "acct:other" || id == "cr:new");
    const float corner = primary || leaves ? r.h / 2 : kSmall.radius;
    const Ink ink = primary ? Ink(C::onAccent) : action ? lit(id, ControlInk::inkOver, ControlInk::ink) : Ink(C::textOff);
    {
        const Pressed press(*this, id, r);
        if (primary) {
            m_c->fillRoundRect(r, corner, T(lit(id, rgb(0xF5B366), C::accent)));
        } else if (leaves) {
            hoverGround(id, r, corner, C::hoverFill);
            m_c->strokeRoundRect(r, corner, kFieldBorder, T(lit(id, ControlInk::hint, ControlInk::borderOver)));
        } else {
            m_c->fillRoundRect(r, corner, T(ControlInk::field));
            m_c->strokeRoundRect(r, corner, 1, T(lit(id, ControlInk::hint, ControlInk::border)));
        }
        text(label, r, 12, ink, primary || leaves ? 700 : 500, 1);
    }
    auto& target = hit(r, id);
    target.round = corner;
    target.gives = true;
    target.down = [action = std::move(action)](const Mouse&) { if (action) action(); };
}

Rect Editor::dialogFrame(const Rect& card, const std::string& title) {
    // The card: #1E1E1E, radius 6; a 41 px title bar and a 49 px footer, each with a 1 px #FFFFFF14 line.
    m_c->fillRoundRect(card, kPopoverRadius, T(ControlInk::popover));
    m_c->strokeRoundRect(card, kPopoverRadius, 1, T(C::panelRing));
    text(title, {card.x + 16, card.y + 11, card.w - 32, 18}, design::fontSize100, C::textStrong, 700);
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
    m_keyed.clear();
    animatingFor(motion::openMs);
    if (kind == "new-project") {
        d.w = 560;
        d.h = 550;
        d.text["location"] = u8s(u8p(m_host.documentsDir()) / "FilmDraft Pro");
        // The first name nobody has used there: a name already taken only leads to a question about replacing a project.
        std::error_code ec;
        for (int n = 1; n < 1000; ++n) {
            d.text["name"] = n == 1 ? std::string("Untitled") : "Untitled " + std::to_string(n);
            if (!fs::exists(u8p(d.text["location"]) / u8p(d.text["name"] + ".fdproj"), ec)) break;
        }
        d.choice["template"] = 0;
        for (std::size_t i = 0; i < std::size(kPresets); ++i)
            if (prefString("General", "Default sequence preset", "") == kPresets[i].name) d.choice["template"] = int(i);
        d.choice["renderer"] = prefString("Graphics", "Renderer", "Automatic") == "Software only";
        d.choice["display"] = std::min(3, std::atoi(prefString("Project", "Display format", "0").c_str()));
        d.choice["audio"] = prefString("Project", "Audio display", "Audio samples") == "Milliseconds";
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
        d.choice["sample"] = 1;
        d.text["vtracks"] = d.text["atracks"] = "3";
        d.text["submixes"] = "0";
        d.choice["mix"] = d.choice["sound"] = 0;
        d.text["channels"] = "4";
        d.choice["preview"] = 0;
        const int n = m_project ? 1 + int(Json::parse(qd_project_info_json(m_project)).value().at("sequences").size()) : 1;
        d.text["name"] = std::string("Sequence ") + (n < 10 ? "0" : "") + std::to_string(n);
        d.flag["bitdepth"] = false;
        d.flag["quality"] = false;
    } else if (kind == "preferences") {
        d.w = std::min(927.f, m_w - 40);
        d.h = std::min(726.f, m_h - 40);
        d.page = "General";
        m_prefScroll = 0;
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
    if (m_btnEdit.open) {
        const float come = m_flow.in("be:in", 0, 1, motion::openMs);
        if (come < 1) m_c->pushMoved({.about = m_btnEdit.anchor, .scale = 0.97f + 0.03f * come, .opacity = come});
        paintButtonEditor(w, h);
        if (come < 1) m_c->popMoved();
    } else {
        m_flow.forget("be:in");
    }
    if (m_work.beside) paintWorkBeside(w, h);
    if (!m_dialog) {
        if (m_dialogAt.w > 0 && m_dialogGoes != Flow::Clock::time_point{}) {  // the one that was just closed goes the way it came
            const float gone = easeOut(progress(m_dialogGoes, motion::closeMs));
            if (gone < 1) {
                m_c->pushMoved({.about = m_dialogAt, .scale = 1 - 0.02f * gone, .opacity = 1 - gone});
                m_c->drawKept(m_dialogAt);
                m_c->popMoved();
                m_flow.mark(Flow::Clock::now() + std::chrono::milliseconds(16));
                return;
            }
        }
        m_dialogAt = {};
        m_dialogGoes = {};
        return;
    }
    if (m_dialogUnder) {  // the dialog this one was asked from stays in sight, and answers nothing until this one closes
        std::optional<Dialog> above = std::exchange(m_dialog, std::exchange(m_dialogUnder, std::nullopt));
        const std::size_t before = m_nextHits.size();
        paintDialog(w, h);
        m_nextHits.resize(before);
        m_dialogUnder = std::exchange(m_dialog, std::move(above));
    }
    if (m_dialog->kind == "palette") {  // the palette dims only below the header (board CommandPalette)
        paintPalette(w, h);
        return;
    }
    // What is behind stays as it is and takes no input: a window over the program, not a curtain in front of it.
    // Opened long before this paint - a script, a window that was hidden - it is simply there.
    if (!m_dialog->painted && m_dialog->openedAt == Flow::Clock::time_point{}) m_dialog->openedAt = Flow::Clock::now();
    const bool first = !std::exchange(m_dialog->painted, true) && Flow::Clock::now() - m_dialog->openedAt < std::chrono::milliseconds(300);
    const float come = first && !reducedMotion() ? 0.f : easeOut(progress(m_dialog->openedAt, motion::openMs));
    if (come < 1) m_flow.mark(Flow::Clock::now() + std::chrono::milliseconds(16));
    struct Began {  // drawing it the first time reads its pages and its icons: the way in begins after that
        Editor* e;
        ~Began() { if (e && e->m_dialog) e->m_dialog->openedAt = Flow::Clock::now(); }
    } began{first ? this : nullptr};
    hit({0, 0, w, h}, "dlg:modal").down = [](const Mouse&) {};
    if (m_dialog->kind == "shortcuts") {  // the board is 1520 x 860: smaller windows draw it smaller
        m_dialog->w = std::min(1520.f, w - 40);
        m_dialog->h = std::round(m_dialog->w * 860 / 1520);
    }
    // In the middle, or where it was pulled to by its title; a hand's breadth of the title always stays in the window.
    const float midX = (w - m_dialog->w) / 2, midY = (h - m_dialog->h) / 2;
    m_dialog->dx = std::clamp(m_dialog->dx, 90 - m_dialog->w - midX, w - 90 - midX);
    m_dialog->dy = std::clamp(m_dialog->dy, -midY, std::max(-midY, h - 41 - midY));
    const Rect card{std::round(midX + m_dialog->dx), std::round(midY + m_dialog->dy), m_dialog->w, m_dialog->h};
    hit({card.x, card.y, card.w, 40}, "dlg:move").down = [this, way = m_mirrored ? -1.f : 1.f](const Mouse& m) {
        startDrag([this, way, x = m.x, y = m.y, dx = m_dialog->dx, dy = m_dialog->dy](const Mouse& mm) {
            if (!m_dialog) return;
            m_dialog->dx = dx + (mm.x - x) * way, m_dialog->dy = dy + mm.y - y;
            m_host.invalidate();
        }, [](const Mouse&) {}, Cursor::Move);
    };
    // It comes up into its place while what is behind it darkens.
    struct Coming {
        Canvas* c;
        ~Coming() { if (c) c->popMoved(); }
    } coming{come < 1 ? m_c : nullptr};
    m_dialogAt = card;
    if (coming.c) m_c->pushMoved({.about = card, .scale = 0.97f + 0.03f * come, .dy = (1 - come) * 8, .opacity = come});
    for (int i = 6; i > 0; --i)  // the shade it throws, deeper towards the card
        m_c->fillRoundRect({card.x - float(i) * 3, card.y - float(i) * 3 + 6, card.w + float(i) * 6, card.h + float(i) * 6}, kPopoverRadius + float(i) * 3, rgba(0x00000016));
    if (m_dialog->kind == "new-project") paintNewProject(card);
    else if (m_dialog->kind == "new-sequence") paintNewSequence(card);
    else if (m_dialog->kind == "preferences") paintPreferences(card);
    else if (m_dialog->kind == "shortcuts") paintShortcuts(card);
    else if (m_dialog->kind == "link-media") paintLinkMedia(card);
    else if (m_dialog->kind == "crash") paintCrashRecovery(card);
    else if (m_dialog->kind == "title-edit") paintTitleEdit(card);
    else if (isClipDialog(m_dialog->kind))
        paintClipDialog(card);
    else if (m_dialog->kind == "simplify") paintSimplify(card);
    else if (m_dialog->kind == "preset-manager") paintPresetManager(card);
    else if (m_dialog->kind == "font-list") paintFontList(card);
    else if (isJobDialog(m_dialog->kind)) paintJobDialog(card);
    else if (m_dialog->kind == "effect-preset") paintEffectPresetDialog(card);
    else if (isOptionDialog(m_dialog->kind)) paintOptionDialog(card);
    else if (m_dialog->kind == "work") paintWork(card);
    else if (m_dialog->kind == "routes") paintRoutes(card);
    else if (m_dialog->kind == "colour") paintColourPicker(card);
    else if (m_dialog->kind == "add-tracks") {
        Dialog& d = *m_dialog;
        const Rect body = dialogFrame(card, "Add Tracks");
        text("Video tracks", {body.x + 16, body.y + 18, 130, 14}, 12, C::textMuted);
        textField("at:video", {body.x + 150, body.y + 12, 70, 24}, d.text["video"]);
        text("Audio tracks", {body.x + 16, body.y + 50, 130, 14}, 12, C::textMuted);
        textField("at:audio", {body.x + 150, body.y + 44, 70, 24}, d.text["audio"]);
        text("Track type", {body.x + 16, body.y + 82, 130, 14}, 12, C::textMuted);
        choiceField("at:sound", {body.x + 150, body.y + 76, 120, 24}, trackSoundLabels(), d.choice["sound"]);
        const float by = card.bottom() - 37;
        dialogButton("at:cancel", cancelRect(card, by), "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
        d.primary = [this] { acceptDialog(); };
        dialogButton("at:ok", okRect(card, by), "OK", true, [this] { acceptDialog(); });
    }
    else if (m_dialog->kind == "delete-tracks") {
        Dialog& d = *m_dialog;
        const Rect body = dialogFrame(card, "Delete Tracks");
        checkBox("dt:video", body.x + 16, body.y + 16, d.flag["video"], "All empty video tracks");
        checkBox("dt:audio", body.x + 16, body.y + 44, d.flag["audio"], "All empty audio tracks");
        const float by = card.bottom() - 37;
        dialogButton("dt:cancel", cancelRect(card, by), "Cancel", false, [this] { m_dialog.reset(); });
        d.primary = [this] { acceptDialog(); };
        dialogButton("dt:ok", okRect(card, by), "OK", true, [this] { acceptDialog(); });
    }
    else if (m_dialog->kind == "edit-text") {
        Dialog& d = *m_dialog;
        const Rect body = dialogFrame(card, d.title);
        textField("et:value", {body.x + 16, body.y + 16, body.w - 32, 24}, d.text["value"]);
        const float by = card.bottom() - 37;
        dialogButton("et:cancel", cancelRect(card, by), "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
        d.primary = [this] { acceptDialog(); };
        dialogButton("et:ok", okRect(card, by), "OK", true, [this] { acceptDialog(); });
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
void Editor::beginWork(const std::string& title, const std::string& what, bool beside) {
    m_work = {title, what, std::chrono::steady_clock::now(), false, false, beside};
    if (beside) {
        m_flow.forget("work:in");
        m_host.invalidate();
        return;
    }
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
    if (m_rendering) qd_render_previews_cancel(m_project), m_workCancel = true;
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
    {
        const auto clock = [](double s) {
            char c[32];
            std::snprintf(c, sizeof c, "%d:%02d", int(s) / 60, int(s) % 60);
            return std::string(c);
        };
        if (m_work.frames > 0) text(shownText("Frame") + " " + std::to_string(std::min(m_work.frames, 1 + (long long)(double(done) * double(m_work.frames)))) + " " + shownText("of") + " " + std::to_string(m_work.frames), {bar.x, bar.bottom() + 30, 220, 14}, 12, C::textMuted);
        text(shownText("Elapsed") + "  " + clock(std::chrono::duration<double>(std::chrono::steady_clock::now() - m_work.since).count()), {bar.right() - 220, bar.bottom() + 30, 220, 14}, 12, C::textMuted, 400, 2);
    }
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

// A render does not hold the program up. Its card stands low on the right, over what is worked on; put down, it goes on
// in the line at the bottom, and a press there brings it back. How it was left is how the next one begins.
void Editor::paintWorkBeside(float w, float h) {
    if (prefBool("Timeline", kWorkBelow, false)) return m_flow.forget("work:in");
    const Rect card{std::round(w - 420 - 18), std::round(h - S::hintStrip - 186 - 14), 420, 186};
    const float come = m_flow.in("work:in", 0, 1, motion::openMs);
    if (come < 1) m_c->pushMoved({.about = card, .dy = (1 - come) * 14, .opacity = come});
    hit(card, "work:card").down = [](const Mouse&) {};
    for (int i = 6; i > 0; --i) m_c->fillRoundRect({card.x - float(i) * 3, card.y - float(i) * 3 + 4, card.w + float(i) * 6, card.h + float(i) * 6}, kPopoverRadius + float(i) * 3, rgba(0x00000014));
    paintWork(card);
    iconButton("work:below", "chevron-down", {card.right() - 36, card.y + 8, 24, 24}, 12, C::text, [this] {
        m_prefs[prefKey("Timeline", kWorkBelow)] = true;
        savePrefs();
        m_host.invalidate();
    });
    m_nextHits.back().tip = shownText("Continue at the bottom");
    if (come < 1) m_c->popMoved();
}

void Editor::askAddTracks() {
    Dialog d;
    d.kind = "add-tracks";
    d.w = 300;
    d.h = 214;
    d.choice["sound"] = 0;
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
    const char* sound = kTrackSounds[std::size_t(std::clamp(m_dialog->choice["sound"], 0, 3))];
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (video == 0 && audio == 0) return;
    for (int i = 0; i < video; ++i) addTrack(m_seq, true);
    for (int i = 0; i < audio; ++i) addTrack(m_seq, false, sound);
    edited();
}

void Editor::askOver(const std::function<void()>& open) {
    m_dialogUnder = std::move(m_dialog);
    m_dialog.reset();
    open();
    if (!m_dialog) {
        m_dialog = std::move(m_dialogUnder);
        m_dialogUnder.reset();
    }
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
    typeInto("et:value", m_dialog->text["value"]);  // typing goes straight into the field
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
    choiceField("np:display", {fx, y, fw, 24}, timeFormats(0), d.choice["display"]);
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
    dialogButton("np:cancel", {card.right() - 75, by, 59, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); });
    d.primary = [this] { acceptDialog(); };
    dialogButton("np:create", {card.right() - 142, by, 59, 24}, "Create", true, [this] { acceptDialog(); });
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
    m_openSeqs.clear();
    m_home = false;
    m_selectedMedia = -1;
    createSequence("Sequence 01", p.w, p.h, p.fpsNum, p.fpsDen);
    qd_history_clear(m_project);
    if (dd.flag["proxies"] && !proxyIds.empty())
        qd_proxies_configure(m_project, u8s(dir / "Proxies").c_str(), proxyIds[std::size_t(std::clamp(dd.choice["proxy"], 0, int(proxyIds.size()) - 1))].c_str(), 1);
    m_prefs[prefKey("Project", "Display format")] = std::to_string(dd.choice["display"]);
    m_prefs[prefKey("Project", "Audio display")] = std::string(dd.choice["audio"] == 1 ? "Milliseconds" : "Audio samples");
    if ((dd.choice["renderer"] == 1) != (prefString("Graphics", "Renderer", "Automatic") == "Software only")) {
        m_prefs[prefKey("Graphics", "Renderer")] = std::string(dd.choice["renderer"] == 1 ? "Software only" : "Automatic");
        applyRenderBackend();
    }
    savePrefs();
    m_projectName = name;
    if (m_seq) qd_project_set_active_sequence(m_project, m_seq);
    if (qd_project_save(m_project, path.c_str(), QD_DOC_MOVIE, 0) == 1) {
        m_projectPath = path;
        rememberRecent(path);
        m_dirty = false;
    }
    // A new project opens on the Import page: files are chosen first, and the first of them gives the sequence its frame.
    m_mode = "import";
    m_importChosen.clear();
    m_importSearch.clear();
    m_importFlags["sequence"] = true;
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
    const qd_id had = m_seq;
    const char* sound = kTrackSounds[std::size_t(std::clamp(dd.choice.at("sound"), 0, 3))];
    createSequence(dd.text.at("name").empty() ? "Sequence" : dd.text.at("name"), w, h, r.num, r.den, kMixes[std::size_t(std::clamp(dd.choice.at("mix"), 0, 3))],
                   std::clamp(std::atoi(dd.text.at("channels").c_str()), 1, 32), sound);
    if (m_seq == had) return;
    constexpr int kRate[] = {44100, 48000, 96000};
    if (const int rate = kRate[std::clamp(dd.choice.at("sample"), 0, 2)]; rate != 48000) qd_sequence_set_format(m_project, m_seq, w, h, r.num, r.den, rate, 0);
    const auto wanted = [&](const char* key, int least, int most) { return std::clamp(std::atoi(dd.text.at(key).c_str()), least, most); };
    for (const bool video : {true, false}) {
        const int want = wanted(video ? "vtracks" : "atracks", video ? 1 : 0, 99);
        std::vector<qd_id> have;
        for (const TrackView& t : m_tracks)
            if (t.video == video) have.push_back(t.id);
        for (int i = int(have.size()); i < want; ++i) addTrack(m_seq, video, sound);
        for (int i = want; i < int(have.size()); ++i) qd_track_remove(m_project, m_seq, have[std::size_t(i)]);
    }
    for (int i = 0; i < wanted("submixes", 0, 16); ++i) qd_submix_add(m_project, m_seq, nullptr);
    edited();
}

void Editor::acceptDialog() {
    if (!m_dialog) return;
    const Step oneStep(*this);
    if (m_dialog->kind == "colour") return closeColourPicker(true);
    if (m_dialog->kind == "delete-tracks") {
        acceptDeleteTracks();
        return;
    }
    if (isClipDialog(m_dialog->kind)) {
        acceptClipDialog();
        return;
    }
    if (m_dialog->kind == "simplify" || m_dialog->kind == "preset-manager" || m_dialog->kind == "font-list" || isJobDialog(m_dialog->kind) || isOptionDialog(m_dialog->kind) || m_dialog->kind == "effect-preset") {
        if (const auto go = m_dialog->primary) go();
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
    if (m_dialog->kind == "routes") return acceptRoutes();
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
        m_soundChanged = m_soundName != prefString("Audio Hardware", "Default output", kWindowsSound);
        applyInterfaceFonts();  // Appearance > Interface font / Numbers font take effect at OK
        applyAccent();          // and so does the accent colour
        applyMemory();
        applyMixdown();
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

void Editor::createSequence(const std::string& name, int w, int h, int fpsNum, int fpsDen, const char* mix, int channels, const char* sound) {
    if (!m_project) return;
    const qd_id seq = qd_sequence_add_mixed(m_project, name.c_str(), w, h, fpsNum, fpsDen, mix, channels);
    if (!seq) {
        m_host.ask("New Sequence", "The sequence was not made:\n" + std::string(qd_last_error()), 1);
        return;
    }
    if (Json::parse(qd_sequence_tracks_json(m_project, seq)).value().size() == 0) {
        for (int i = 0; i < 3; ++i) addTrack(seq, true);
        for (int i = 0; i < 3; ++i) addTrack(seq, false, sound);
    }
    stopPlayback();
    leaveSequence();
    m_seq = seq;
    m_position = 0;
    m_in = m_out = -1;
    m_selected.clear();
    m_dirty = true;
    refresh();
    startPlayback();
}

void Editor::fitToFirst(int width, int height, double fps) {
    if (!m_project || !m_seq || width < 16 || height < 16 || !m_clips.empty() || !prefBool("Timeline", "Show clip mismatch warning dialog", true)) return;
    int w = 0, h = 0, num = 0, den = 1, rate = 0;
    if (qd_sequence_format(m_project, m_seq, &w, &h, &num, &den, &rate) != 1 || den <= 0) return;
    const auto [n, d] = rateOf(fps > 0 ? fps : double(num) / den);
    if (w == width && h == height && std::fabs(double(n) / d - double(num) / den) < 0.01) return;
    if (m_host.ask("Clip Mismatch Warning", "The clip's frame size or rate is not the one this sequence has. Should the sequence take the clip's?", 2,
                   {"Change Sequence Settings", "Keep Existing Settings"}) != 0)
        return;
    qd_sequence_set_format(m_project, m_seq, width, height, n, d, rate, 0);
    refresh();
}

// ---------------------------------------------------------------- New Sequence (board NewSequence)
void Editor::paintNewSequence(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "New Sequence");
    // The presets stand on the left; the tabs are what is set beside them.
    m_c->fillRect({card.x, card.y + 73, card.w, 1}, T(C::fieldRing));
    float tx = card.x + 22;
    if (d.page.empty()) d.page = "Settings";
    for (const char* t : {"Settings", "Tracks"}) {
        const bool on = d.page == t;
        const float w = measure(t, 12);
        const std::string id = std::string("ns:tab:") + t;
        text(t, {tx, card.y + 50, w + 2, 14}, 12, on ? Ink(C::textStrong) : lit(id, C::textStrong, C::textMuted));
        hit({tx - 8, card.y + 44, w + 18, 28}, id, Cursor::Hand).down = [this, t](const Mouse&) { m_dialog->page = t; m_editId.clear(); m_editText = nullptr; };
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
        else hoverGround(id, {card.x + 8, py, 203, 26}, 3, C::hoverFill);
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
    if (!m_sequences.empty()) {  // the settings of a sequence that is there already
        const std::string say = shownText("Load from Sequence…");
        const float w = measure(say, 12) + 26;
        const Rect r{card.right() - 16 - w, card.y + 44, w, 24};
        text(say, {r.x + 6, r.y + 5, w - 20, 14}, 12, lit("ns:load", C::textStrong, C::text));
        icon("chevron-down", {r.right() - 14, r.y + 8, 9, 9}, C::textMuted);
        hit(r, "ns:load", Cursor::Hand).down = [this, r](const Mouse&) {
            std::vector<MenuItem> items;
            for (const SequenceView& s : m_sequences) {
                MenuItem it;
                it.label = s.name;
                it.command = std::to_string(s.id);
                items.push_back(it);
            }
            const std::string got = menu(items, r.x, r.bottom() + 2);
            if (got.empty() || !m_dialog) return;
            const qd_id from = std::strtoull(got.c_str(), nullptr, 10);
            int w = 0, h = 0, num = 25, den = 1, rate = 48000, video = 0, audio = 0;
            if (qd_sequence_format(m_project, from, &w, &h, &num, &den, &rate) != 1) return;
            Dialog& to = *m_dialog;
            to.choice["preset"] = int(std::size(kPresets)) - 1;
            to.text["width"] = std::to_string(w), to.text["height"] = std::to_string(h);
            to.choice["rate"] = rateIndex(num, den);
            to.choice["sample"] = rate == 44100 ? 0 : rate == 96000 ? 2 : 1;
            if (const auto tracks = Json::parse(qd_sequence_tracks_json(m_project, from)); tracks && tracks.value().isArray())
                for (const Json& t : tracks.value().asArray()) ++(t.at("kind").asString() == "video" ? video : audio);
            int channels = 2;
            const std::string mix = qd_sequence_mix(m_project, from, &channels);
            to.choice["mix"] = int(std::ranges::find_if(kMixes, [&](const char* m) { return mix == m; }) - std::begin(kMixes)) % int(std::size(kMixes));
            if (mix == "multichannel") to.text["channels"] = std::to_string(channels);
            to.text["vtracks"] = std::to_string(std::max(1, video)), to.text["atracks"] = std::to_string(std::max(1, audio));
        };
    }
    if (d.page == "Tracks") {
        section("VIDEO");
        label("Video tracks");
        numericField("ns:vtracks", {fx, y, 70, 24}, d.text["vtracks"], 1, 1, 99, nullptr);
        y += 40;
        section("AUDIO");
        label("Mix");
        choiceField("ns:mix", {fx, y, 160, 24}, mixLabels(), d.choice["mix"]);
        y += 32;
        label("Number of channels");
        // Only a multichannel mix has a number to choose; the others have their own.
        if (const int mix = d.choice["mix"]; mix == 3) numericField("ns:channels", {fx, y, 70, 24}, d.text["channels"], 1, 1, 32, nullptr);
        else text(mix == 1 ? "6" : mix == 2 ? "1" : "2", {fx + 8, y + 4, 60, 14}, 12, C::textOff);
        y += 32;
        label("Audio tracks");
        numericField("ns:atracks", {fx, y, 70, 24}, d.text["atracks"], 1, 0, 99, nullptr);
        y += 32;
        label("Track type");
        choiceField("ns:sound", {fx, y, 160, 24}, trackSoundLabels(), d.choice["sound"]);
        y += 32;
        label("Submix tracks");
        numericField("ns:submixes", {fx, y, 70, 24}, d.text["submixes"], 1, 0, 16, nullptr);
    } else {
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
    choiceField("ns:sample", {fx, y, fw, 24}, {"44100 Hz", "48000 Hz", "96000 Hz"}, d.choice["sample"]);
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
    }
    // Footer: the sequence's name, Save Preset…, Cancel, OK.
    const float by = card.bottom() - 37;
    text("Sequence name", {card.x + 16, by + 5, 110, 14}, 12, C::textMuted);
    textField("ns:name", {card.x + 134, by, 260, 24}, d.text["name"]);
    dialogButton("ns:cancel", cancelRect(card, by), "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); });
    d.primary = [this] { acceptDialog(); };
    dialogButton("ns:ok", okRect(card, by), "OK", true, [this] { acceptDialog(); });
}

// ---------------------------------------------------------------- Preferences (board Preferences / Prefs-*)
// Back to how the program starts: one page of it, or everything. It takes hold at OK; Cancel brings back what was set.
void Editor::resetPrefs() {
    const std::string page = m_dialog ? m_dialog->page : std::string();
    const int which = m_host.ask("Reset Preferences", "Which settings go back to how the program starts?", 3, {"This page", "All pages", "Cancel"});
    if (which != 0 && which != 1) return;
    std::vector<std::string> gone;
    for (const auto& [key, value] : m_prefs.asObject())
        for (const char* p : {"General", "Appearance", "Audio", "Audio Hardware", "Auto Save", "Graphics", "Labels", "Media", "Media Cache", "Memory", "Playback", "Timeline", "Trim", "Transcription"})
            if ((which == 1 || page == p) && key.rfind(std::string(p) + "/", 0) == 0) gone.push_back(key);
    for (const std::string& key : gone) m_prefs.asObject().erase(key);
    m_dialog->text.clear();
    m_editId.clear();
    m_editText = nullptr;
    applyLabels();
    applyAccent();
    rebuildColors();
}

void Editor::paintPreferences(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Preferences");
    const char* pages[] = {"General", "Appearance", "Audio", "Audio Hardware", "Auto Save", "Collaboration", "Graphics", "Labels",
                           "Media", "Media Cache", "Memory", "Playback", "Timeline", "Trim", "Transcription"};
    const Rect list{card.x + 20, card.y + 51, 210, card.h - 51 - 58};
    m_c->fillRoundRect(list, 4, T(ControlInk::field));
    m_c->strokeRoundRect(list, 4, 1, T(ControlInk::border));
    float y = list.y + 2;
    for (const char* p : pages) {
        // Every page stays in the list. One that cannot change the program yet is greyed, cannot be opened, and says
        // why on hover (Editor::prefPageWhy); it opens by itself once one of its settings reaches something.
        const std::string why = prefPageWhy(p);
        const bool on = d.page == p && why.empty();
        const std::string id = std::string("pref:page:") + p;
        const Rect row{list.x + 1, y, list.w - 2, 24};
        if (on) m_c->fillRect(row, T(ControlInk::ground));
        else if (why.empty()) hoverGround(id, row, 0, C::hoverFill);
        text(p, {row.x + 6, y + 5, row.w - 12, 14}, 12, !why.empty() ? Ink(C::textOff) : on ? Ink(C::textStrong) : lit(id, C::textStrong, C::text));
        auto& h = hit(row, id);
        if (why.empty()) h.down = [this, page = std::string(p)](const Mouse&) {
            m_dialog->page = page;
            m_prefScroll = 0;
            m_editId.clear();
            m_editText = nullptr;
        };
        else {
            h.tip = p;
            h.tipWhy = why;
        }
        y += 24;
    }
    paintPrefsPage(card, d.page);

    const float by = card.bottom() - 37;
    const float helpW = std::ceil(measure(shownText("Help"), 12, 500)) + 20;
    dialogButton("pref:help", {card.x + 20, by, helpW, 24}, "Help", false, [this] { m_host.openUrl("https://help.effectdraft.com/"); });
    dialogButton("pref:reset", {card.x + 20 + helpW + 8, by, std::ceil(measure(shownText("Reset…"), 12, 500)) + 20, 24}, "Reset…", false, [this] { resetPrefs(); });
    dialogButton("pref:cancel", cancelRect(card, by), "Cancel", false, [this] {
        m_prefs = m_prefsBefore;  // what was changed on the pages is put back
        applyLabels();
        rebuildColors();
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
    });
    d.primary = [this] { acceptDialog(); };
    dialogButton("pref:ok", okRect(card, by), "OK", true, [this] { acceptDialog(); });
}

}  // namespace fd
