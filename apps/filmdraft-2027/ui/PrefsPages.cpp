// FilmDraft Pro 2027 - the Preferences pages drawn from their boards (Prefs-*.json): every row of a page board
// becomes the control it shows - a dropdown, a field, a checkbox, a radio button, a slider, a button - at the board's
// place, with the board's value as the default. What the user sets is kept in preferences.json in the settings
// folder (OK saves, Cancel puts back). Values that name the Mac on a board (Core Audio, ~/Library) are this
// computer's real ones on Windows.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#include <cstdlib>
#include <cstdio>
#endif

#include "Editor.h"
#include "Style.h"
#include "draftui/Board.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::vector<std::string> sequencePresetNames();  // Dialogs.cpp

struct PrefWidget {
    enum Kind { Header, Text, Choice, Field, Check, Radio, Slider, Button, Swatch, Bar } kind = Text;
    Rect r;                // board coordinates
    std::string label;     // the row's label (or the text itself)
    std::string value;     // dropdown / field value, button caption
    bool on = false;       // checkbox / radio
    double amount = 0;     // slider / bar 0..1
    Color colour{0};       // swatch / text colour
    float size = 12;
    int weight = 400;
};

namespace {
constexpr float kCardX = 80, kCardY = 45;

double installedRamGB() {
#ifdef _WIN32
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    return GlobalMemoryStatusEx(&m) ? double(m.ullTotalPhys) / (1024.0 * 1024 * 1024) : 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && size > 0 ? double(pages) * double(size) / (1024.0 * 1024 * 1024) : 0;
#endif
}

std::string gb(double v) {
    char b[32];
    std::snprintf(b, sizeof b, v >= 10 ? "%.0f GB" : "%.1f GB", v);
    return b;
}  // the dialog card's place on every Prefs-* board


bool within(float a, float b, float tol) { return std::abs(a - b) <= tol; }
bool isAmber(Color c) { return c == rgb(0xF0A34A); }

std::vector<PrefWidget> parsePage(const Board& b) {
    std::vector<const BoardItem*> items;
    for (const auto& it : b.items)
        if (it.r.x >= 280 && it.r.y >= 90 && it.r.y <= 600) items.push_back(&it);
    std::vector<bool> used(items.size(), false);
    auto textAt = [&](auto pred) -> int {
        for (std::size_t i = 0; i < items.size(); ++i)
            if (!used[i] && items[i]->kind == BoardItem::Kind::Text && pred(*items[i])) return int(i);
        return -1;
    };
    std::vector<PrefWidget> out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const BoardItem& it = *items[i];
        if (it.kind != BoardItem::Kind::Box || used[i]) continue;
        const Rect r = it.r;
        PrefWidget w;
        w.r = r;
        auto labelLeft = [&] {
            const int l = textAt([&](const BoardItem& t) { return t.r.x < r.x && within(t.r.y, r.y + r.h / 2 - 7, 5); });
            if (l >= 0) { used[std::size_t(l)] = true; return items[std::size_t(l)]->text; }
            return std::string();
        };
        auto labelRight = [&] {
            const int l = textAt([&](const BoardItem& t) { return t.r.x > r.x && t.r.x < r.x + 40 && within(t.r.y, r.y, 4); });
            if (l >= 0) { used[std::size_t(l)] = true; return items[std::size_t(l)]->text; }
            return std::string();
        };
        auto inside = [&] {
            const int l = textAt([&](const BoardItem& t) { return t.r.x >= r.x && t.r.x <= r.right() && t.r.y >= r.y && t.r.y <= r.bottom(); });
            if (l >= 0) { used[std::size_t(l)] = true; return items[std::size_t(l)]->text; }
            return std::string();
        };
        if (within(r.h, 24, 0.5f) && r.w > 40) {
            const bool button = it.radius >= 10;
            bool chevron = false;
            for (std::size_t k = 0; k < items.size(); ++k)
                if (items[k]->kind == BoardItem::Kind::Image && items[k]->r.x >= r.x && items[k]->r.right() <= r.right() + 1 && items[k]->r.y >= r.y &&
                    items[k]->r.bottom() <= r.bottom() + 1) {
                    chevron = true;
                    used[k] = true;
                }
            w.value = inside();
            w.kind = button ? PrefWidget::Button : chevron ? PrefWidget::Choice : PrefWidget::Field;
            w.label = labelLeft();
            if (w.kind == PrefWidget::Field && w.label.empty()) {
                // a field after a colour swatch (Labels) is that label's name
                for (auto& s : out)
                    if (s.kind == PrefWidget::Swatch && within(s.r.y + 7, r.y + 12, 6)) w.label = "Label " + std::to_string(&s - &out[0]);
                if (w.label.empty()) w.label = "Field " + std::to_string(out.size());
            }
            out.push_back(w);
        } else if (within(r.w, 16, 0.5f) && within(r.h, 16, 0.5f)) {
            w.kind = PrefWidget::Swatch;
            w.colour = it.fill;
            out.push_back(w);
        } else if (within(r.w, 14, 0.5f) && within(r.h, 14, 0.5f) && it.radius < 6) {
            if (it.fill.a() > 0 && !isAmber(it.fill)) {
                w.kind = PrefWidget::Swatch;
                w.colour = it.fill;
            } else {
                w.kind = PrefWidget::Check;
                w.on = isAmber(it.fill);
                w.label = labelRight();
            }
            out.push_back(w);
        } else if (within(r.w, 14, 0.5f) && within(r.h, 14, 0.5f) && it.radius >= 6) {
            // a slider's knob is part of its slider; otherwise a radio button
            bool knob = false;
            for (const auto* o : items)
                if (o->kind == BoardItem::Kind::Box && within(o->r.h, 4, 0.5f) && within(o->r.y + 2, r.y + 7, 3)) knob = true;
            if (knob) continue;
            w.kind = PrefWidget::Radio;
            w.on = it.fill.a() > 0 || (it.ringWidth >= 3 && isAmber(it.ring));  // selected: a thick amber ring
            for (const auto* o : items)  // a selected radio button has a small dot inside
                if (o != &it && o->kind == BoardItem::Kind::Box && o->r.w < 10 && o->r.x > r.x && o->r.right() < r.right() && o->r.y > r.y) w.on = true;
            w.label = labelRight();
            out.push_back(w);
        } else if ((within(r.h, 4, 0.5f) || within(r.h, 10, 0.5f)) && r.w > 40 && !isAmber(it.fill)) {
            w.kind = within(r.h, 4, 0.5f) ? PrefWidget::Slider : PrefWidget::Bar;
            for (std::size_t k = 0; k < items.size(); ++k)
                if (items[k]->kind == BoardItem::Kind::Box && isAmber(items[k]->fill) && within(items[k]->r.y, r.y, 0.5f) && within(items[k]->r.x, r.x, 0.5f)) {
                    w.amount = items[k]->r.w / r.w;
                    used[k] = true;
                }
            w.label = labelLeft();
            if (w.kind == PrefWidget::Slider) {
                const int v = textAt([&](const BoardItem& t) { return t.r.x > r.right() && within(t.r.y, r.y - 5, 5); });
                if (v >= 0) { used[std::size_t(v)] = true; w.value = items[std::size_t(v)]->text; }
            }
            out.push_back(w);
        } else {
            continue;
        }
        used[i] = true;
    }
    // what is left: section titles and plain text (notes, sizes...)
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (used[i] || items[i]->kind != BoardItem::Kind::Text) continue;
        PrefWidget w;
        w.r = items[i]->r;
        w.label = items[i]->text;
        w.size = items[i]->size;
        w.weight = items[i]->weight;
        w.colour = items[i]->color;
        w.kind = items[i]->weight >= 600 && items[i]->size <= 11.5f ? PrefWidget::Header : PrefWidget::Text;
        out.push_back(w);
    }
    return out;
}
}  // namespace

// A board's sample figure as it is on this computer (installed RAM, the media cache's size).
std::string Editor::liveText(const std::string& page, const std::string& s) {
    if (page == "Memory") {
        const double total = installedRamGB(), reserved = std::min(std::atof(prefString("Memory", "RAM reserved for other apps", "16").c_str()), total * 0.75);
        if (s.rfind("Installed RAM", 0) == 0) return "Installed RAM " + gb(total);
        if (s.rfind("FilmDraft Pro and other EffectDraft apps", 0) == 0) return "FilmDraft Pro and other EffectDraft apps " + gb(std::max(0.0, total - reserved));
        if (s.rfind("Other apps", 0) == 0) return "Other apps " + gb(reserved);
    }
    if (page == "Media Cache" && s.rfind("Using ", 0) == 0) {
        const std::filesystem::path dir = prefString("Media Cache", "Cache files", prefDefault("Media Cache", "Cache files", ""));
        std::error_code ec;
        std::uintmax_t used = 0;
        if (std::filesystem::exists(dir, ec))
            for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
                if (it->is_regular_file(ec)) used += it->file_size(ec);
        std::filesystem::path probe = dir;
        while (!probe.empty() && !std::filesystem::exists(probe, ec)) probe = probe.parent_path();
        const auto space = std::filesystem::space(probe.empty() ? std::filesystem::path(".") : probe, ec);
        return "Using " + gb(double(used) / (1024.0 * 1024 * 1024)) + " of " + gb(ec ? 0 : double(space.capacity) / (1024.0 * 1024 * 1024));
    }
    return s;
}

// The key a control's value is stored under: page/label, exactly as the board writes the row.
std::string Editor::prefKey(const std::string& page, const std::string& label) const {
    if (label == "Rectify audio waveforms") return "Timeline view/Rectified Audio Waveforms";  // the one the timeline's own menu has
    return page + "/" + label;
}

// Where a board's sample is not what the program does when nobody has chosen.
namespace {
std::filesystem::path pathOf(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string utf8Of(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}
bool checkDefault(const std::string& key, bool board) {
    static const std::set<std::string, std::less<>> off{"Timeline/Snap playhead in Timeline when Snap is enabled",
                                                        "Timeline/Display out of sync indicators for unlinked clips",
                                                        "Trim/Allow selection tool to choose Roll and Ripple trims without modifier key"};
    return board && !off.count(key);
}
}  // namespace

int Editor::manyFrames(const char* page, const char* label) const { return std::clamp(std::atoi(prefString(page, label, "5").c_str()), 1, 1000); }

std::string Editor::cacheDir() const {
    const std::string own = prefString("Media Cache", "Cache files", "");
    return own.empty() || own == utf8Of(pathOf(m_host.settingsDir()) / "Media Cache") ? utf8Of(pathOf(m_host.settingsDir()) / "Media Cache") : own;
}

// Preferences > Media Cache: what nobody has used for so many days goes, or the oldest until the rest is a tenth of the
// disk. Only what the program itself measured into its own folder, and all of it can be measured again.
void Editor::tidyCache(bool all) {
    const std::string rule = prefString("Media Cache", "radio@286", "Delete cache files older than");
    if (!all && rule == "Do not delete cache files automatically") return;
    const double days = std::max(1.0, std::atof(prefString("Media Cache", "Field 7", "90").c_str()));
    m_background.run([dir = pathOf(cacheDir()) / "Waveforms", all, days, bySize = rule.rfind("Delete oldest", 0) == 0] {
        namespace fs = std::filesystem;
        struct File { fs::path path; fs::file_time_type at; std::uintmax_t bytes; };
        std::vector<File> files;
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code each;
            if (it->path().extension() == ".edpeak" && it->is_regular_file(each)) files.push_back({it->path(), it->last_write_time(each), it->file_size(each)});
        }
        std::ranges::sort(files, {}, &File::at);
        const auto old = fs::file_time_type::clock::now() - std::chrono::hours(std::int64_t(days * 24));
        std::uintmax_t total = 0;
        for (const File& f : files) total += f.bytes;
        const auto disk = fs::space(dir, ec);
        const std::uintmax_t most = ec ? 0 : disk.capacity / 10;
        for (const File& f : files) {
            if (!(all || (bySize ? most > 0 && total > most : f.at < old))) break;  // oldest first: the rest stay
            if (std::error_code gone; fs::remove(f.path, gone)) total -= f.bytes;
        }
    });
}

void Editor::openAtStart() {
    tidyCache();
    if (prefString("General", "Show", "Home") != "Most recent project" || !m_home) return;
    const auto known = recent();
    std::error_code ec;
    if (!known.empty() && std::filesystem::exists(pathOf(known.front()), ec)) openProject(known.front());
}

// A preference control is either read by the program, or it states why it cannot be used. Nothing on a Preferences
// page is left looking live and doing nothing: the user found the whole Text section of Graphics inert.
namespace {
// The settings the program actually reads. A control whose key is not here and has no reason below is one nobody has
// decided about yet, and the test names it.
const std::set<std::string, std::less<>> kReadByCode{
    "Audio/Play audio while scrubbing",
    "Transcription/Caption line length",
    "Transcription/Language",
    "General/Show",
    "General/When opening a project",
    "Audio/Automatch time",
    "Audio/Large volume adjustment",
    "Playback/Preroll",
    "Playback/Postroll",
    "Playback/Step forward / back many frames",
    "Timeline/Audio transition",
    "Timeline/Mouse scrolling",
    "Timeline/Snap playhead in Timeline when Snap is enabled",
    "Timeline/Show clip mismatch warning dialog",
    "Timeline/Display out of sync indicators for unlinked clips",
    "Timeline/Rectify audio waveforms",
    "Trim/Large trim offset",
    "Trim/Allow selection tool to choose Roll and Ripple trims without modifier key",
    "Trim/Play around edit after trim",
    "Media Cache/Do not delete cache files automatically",
    "Media Cache/Delete cache files older than",
    "Media Cache/Field 7",
    "Media Cache/Delete oldest cache files when cache exceeds",
    "Appearance/Brightness",
    "Appearance/Interactive controls",
    "Appearance/Focus indicators",
    "Labels/Audio",
    "Labels/Graphic",
    "Labels/New audio tracks",
    "Labels/New video tracks",
    "Labels/Sequence",
    "Labels/Video",
    "Auto Save/Automatically save projects",
    "Auto Save/Auto Save also saves the current project",
    "Auto Save/Keep versions",
    "Auto Save/Location",
    "Auto Save/Save every",
    "General/Show tool tips",
    "General/Default sequence preset",
    "General/New in 2027",
    "Media Cache/Cache files",
    "Memory/RAM reserved for other apps",
    "Timeline/Playback auto-scrolling",
    "Timeline/Still image",
    "Timeline/Video transition",
    "Audio Hardware/Default output",
    "Audio Hardware/Default input",
    "Graphics/Renderer",
    "Graphics/Default font",
    "Graphics/Default size",
    "Graphics/Paragraph direction",
    "Appearance/Interface language",
    "Appearance/Interface scale",
    "Appearance/Right-to-left panel layout",
    "Appearance/Use Vazirmatn for Arabic text"};

// Controls that cannot work, with the reason shown on hover. Key: page/label, exactly as the board writes the row.
const std::map<std::string, const char*, std::less<>> kWhyNot{
    {"General/Double-click", "A bin opens in its place in the list. There are no windows or tabs of single bins yet."},
    {"General/+ Ctrl", "A bin opens in its place in the list. There are no windows or tabs of single bins yet."},
    {"General/+ Alt", "A bin opens in its place in the list. There are no windows or tabs of single bins yet."},
    {"General/Show events indicator", "The bell in the header is always there and opens the Events panel."},
    {"General/Render audio when rendering video", "Rendering makes the picture's previews. The sound is always mixed as it plays, so it has nothing to render."},
    {"General/Display colour management settings", "The colour settings of a sequence are always shown in Sequence Settings."},
    {"Audio/5.1 mixdown type", "The engine mixes in stereo, so there is no 5.1 sound to fold down."},
    {"Audio/Mute input during timeline recording", "The microphone is never played back while it records, so there is nothing to mute."},
    {"Audio/Maintain pitch while shuttling", "At other speeds than its own the sound goes up and down with the speed."},
    {"Audio/Audio editor", "Sound is edited here, in Essential Sound and the mixer. No other program is started."},
    {"Auto Save/Save backup project to cloud", "Projects are kept on this computer. There is no cloud folder to save to yet."},
    {"Media/Indeterminate media timebase", "Every kind of file the program reads says its own rate."},
    {"Media/Timecode", "The Source monitor counts from the file's first frame."},
    {"Media/Frame count", "Frames are counted from 0."},
    {"Media/Write XMP ID to files on import", "The program never writes into the files you import."},
    {"Media/Enable clip and XMP metadata linking", "The program never writes into the files you import."},
    {"Media/Include captions on import", "Captions come in from their own file: File > Import."},
    {"Media/Allow duration to change on refresh", "A file that got shorter or longer is read again as it is now."},
    {"Media/Enable accelerated Intel H.264 decoding", "The program takes the fastest decoder the computer has by itself, whoever made it."},
    {"Media Cache/Database", "What is in the cache is read from the cache folder itself; there is no second file."},
    {"Memory/Optimise rendering for", "The engine measures the free memory and decides by itself how much to keep."},
    {"Playback/Pause media encoder queue during playback", "An export runs on its own and gives way to playback by itself."},
    {"Playback/Use frame-accurate scrubbing", "Scrubbing always shows the frame under the playhead."},
    {"Playback/Disable video output when in background", "There is no separate video device the picture is sent to."},
    {"Playback/Transmit to", "There is no separate video device the picture is sent to."},
    {"Playback/Audio device", "The sound device is chosen in Audio Hardware."},
    {"Trim/Audio large trim offset", "Trims go by whole frames of the sequence, sound included."},
    {"Trim/Show trim view in Program monitor while trimming", "Trim Edit opens from Sequence > Trim Edit."},
    {"Transcription/Transcribe on import", "Text comes from the words only when you ask for it, in the Text panel."},
    {"Transcription/Recognise different speakers", "The speech model writes the words, not who said them."},
    {"Transcription/Processing", "Speech is always read on this computer, and nothing is sent anywhere."},
    {"Transcription/Caption duration", "A caption lasts as long as its words are spoken."},
    {"Transcription/Mark filler words", "The speech model writes the words, not which of them are fillers."},
    {"Graphics/Text engine",
     "The engine has one text engine: FriBidi shaping with DirectWrite (fontconfig on Linux). There is nothing to "
     "choose between."},
    {"Graphics/Install fonts used in templates automatically",
     "The program never writes to the system fonts folder, so it cannot install a font for you. Put the font in the "
     "Windows fonts folder yourself and it appears in the list."},
    {"Graphics/Show safe margins when a text layer is selected",
     "Safe margins are not drawn in the Program Monitor yet. The engine and the monitor have no title-safe or "
     "action-safe overlay."},
    {"Audio Hardware/Device class",
     "The engine opens one output device through WASAPI's shared mode, so there is no device class to choose."},
    {"Audio Hardware/Master clock",
     "One device is open at a time and it is always the clock. There is nothing here to sync to."},
    {"Audio Hardware/I/O buffer size",
     "The engine takes the buffer and the latency from the device itself (GetDevicePeriod), so a size chosen here "
     "would change nothing."},
    {"Audio Hardware/Sample rate",
     "The device runs at its own mix rate and the engine resamples the sequence to it, so a rate chosen here would "
     "change nothing."},
    {"Audio Hardware/Output mapping",
     "The engine opens the device's default stereo pair. Channel mapping needs a multi-output path it does not have."}};
}  // namespace

const char* prefWhyNot(const std::string& key) {
    if (key == "Appearance/Use Vazirmatn for Arabic text" && draftui::Fonts::ui() == draftui::Fonts::house)
        return "The interface font has its own Arabic letters, so Arabic text is already in it.";
    const auto it = kWhyNot.find(key);
    return it == kWhyNot.end() ? "" : it->second;
}

bool prefReadByCode(const std::string& key) {
    if (kReadByCode.count(key)) return true;
    // Keys the program builds at run time: one favourite per effect, the monitor's button set.
    return key.rfind("Effects/favourite:", 0) == 0 || key.rfind("Monitor/", 0) == 0;
}


// The renderer choice reaches the engine: 0 automatic, 1 software only, 2 GPU (the C API's own numbers).
void Editor::paintThemeCard(const Rect& r, const std::string& theme) {
    auto& colours = m_themeCards[theme + "/" + accentId()];
    if (!colours) {
        const auto t = ThemeTokens::load(m_paths.tokens);
        if (!t || !t.value().hasTheme(theme)) return;
        colours = t.value().boardColors(theme, accentId());
    }
    const auto put = [&](float x, float y, float w, float h, Color c) { m_c->fillRect({r.x + x, r.y + y, w, h}, colours(c)); };
    m_c->fillRoundRect(r, 2, colours(C::panel));
    put(0, 0, r.w, 6, C::control);
    for (int i = 0; i < 3; ++i) m_c->fillRoundRect({r.x + 4 + 4.f * float(i), r.y + 2, 2, 2}, 1, colours(C::text));
    put(r.w - 12, 2, 8, 2, C::text);
    put(0, 6, 8, r.h - 6, C::field);
    put(2, 9, 3, 4, C::accent);
    put(16, 14, 26, 17, C::textStrong);
    put(48, 6, 16, r.h - 6, C::field);
    for (const float y : {15.f, 21.f}) {
        put(50, y, 5, 2, C::accent);
        m_c->fillRoundRect({r.x + 57, r.y + y - 1, 4, 4}, 2, colours(C::textMuted));
    }
    put(8, 34, 40, 1, C::textFaint);
    put(12, 37, 22, 3, C::accent);
    m_c->strokeRoundRect(r, 2, 1, T(C::fieldRing));
}

void Editor::applyRenderBackend() {
    if (!m_project) return;
    const std::string v = prefString("Graphics", "Renderer", "Automatic");
    qd_render_set_backend(m_project, v == "Software only" ? 1 : v == "GPU" ? 2 : 0);
}

// The two switches the boards put on Preferences > Appearance (board Prefs-Appearance), read the same way the pages
// write them: Interface language picks the Arabic strings, Right-to-left panel layout mirrors the screens, and Use
// Vazirmatn for Arabic text picks the Arabic font over the interface font.
void Editor::applyLanguage() {
    m_arabic = prefString("Appearance", "Interface language", "English") == "العربية";
    m_rtl = prefBool("Appearance", "Right-to-left panel layout", false);
    // The house font writes Arabic itself: a second family for it would set the letters and the figures apart again.
    m_arabicFont = prefBool("Appearance", "Use Vazirmatn for Arabic text", true) && draftui::Fonts::ui() != draftui::Fonts::house;
}

// Of Windows' own scale; a value from before this was a choice, or none, is Windows' own.
float Editor::interfaceScale() const {
    const int percent = std::atoi(prefString("Appearance", "Interface scale", "").c_str());
    return percent >= 50 && percent <= 200 ? float(percent) / 100.f : 1.f;
}

void Editor::loadPrefs() {
    std::ifstream in(std::filesystem::path(m_host.settingsDir()) / "preferences.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    auto j = Json::parse(ss.str());
    m_prefs = j && j.value().isObject() ? j.value() : Json::object();
    // Until this version the page wrote down the name of whatever Windows was playing to on the day it was opened, and the
    // sound stayed there for good. Nobody chose that: it follows Windows again, once.
    if (const std::string told = prefKey("Audio Hardware", "Can follow Windows"); !m_prefs.contains(told)) {
        for (const char* label : {"Default output", "Audio device", "Master clock"}) m_prefs.asObject().erase(prefKey("Audio Hardware", label));
        m_prefs[told] = true;
    }
    for (const auto& [label, to] : {std::pair{"Picture tracks' height", &m_videoHeight}, std::pair{"Sound tracks' height", &m_audioHeight}})
        if (const Json& h = m_prefs.at(prefKey("Timeline view", label)); h.isNumber()) *to = std::clamp(float(h.asNumber()), 0.6f, 6.f);
    applyInterfaceFonts();
    applyLabels();
    applyAccent();
    m_host.interfaceScaleChanged();
}

void Editor::keepTrackHeights() {
    m_prefs[prefKey("Timeline view", "Picture tracks' height")] = double(m_videoHeight);
    m_prefs[prefKey("Timeline view", "Sound tracks' height")] = double(m_audioHeight);
    savePrefs();
}

// Appearance > Interface font / Numbers font: any family in the fonts folder (so a font an update adds there can
// be chosen); a name that is not there, or no setting, is the design's own (Fonts::offer).
std::vector<std::string> Editor::interfaceFontChoices() const { return draftui::fontFamiliesIn(m_paths.fonts); }

void Editor::applyInterfaceFonts() {
    const auto have = interfaceFontChoices();
    draftui::Fonts::offer(have);
    auto pick = [&](const std::string& label) {
        const std::string want = prefString("Appearance", label, "");
        return std::find(have.begin(), have.end(), want) != have.end() ? want : std::string();
    };
    draftui::Fonts::set(pick("Interface font"), pick("Numbers font"));
    m_host.invalidate();
}

void Editor::savePrefs() {
    m_host.interfaceScaleChanged();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(m_host.settingsDir()), ec);
    writeOwned(std::filesystem::path(m_host.settingsDir()) / "preferences.json", m_prefs.dump(), "your preferences");
}

std::string Editor::prefString(const std::string& page, const std::string& label, const std::string& fallback) const {
    const std::string k = prefKey(page, label);
    return m_prefs.isObject() && m_prefs.contains(k) && m_prefs.at(k).isString() ? m_prefs.at(k).asString() : fallback;
}

bool Editor::prefBool(const std::string& page, const std::string& label, bool fallback) const {
    const std::string k = prefKey(page, label);
    return m_prefs.isObject() && m_prefs.contains(k) && m_prefs.at(k).isBool() ? m_prefs.at(k).asBool() : fallback;
}

Json Editor::audioDevices() {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lk(m_devices->m);
    if (!m_devices->asking && now - m_devices->at > std::chrono::seconds(5)) {
        m_devices->asking = true;
        std::thread([list = m_devices] {
            const auto j = Json::parse(qd_audio_devices_json());
            const auto in = Json::parse(qd_audio_capture_devices_json());
            std::lock_guard lk(list->m);
            if (j && j.value().isArray()) list->devices = j.value();
            if (in && in.value().isArray()) list->inputs = in.value();
            list->at = std::chrono::steady_clock::now();
            list->asking = false;
            list->fresh = true;  // tick() paints the page again
        }).detach();
    }
    return m_devices->devices;
}

// The choices a dropdown offers: the board's value first, then the others the setting has.
std::vector<std::string> Editor::prefChoices(const std::string& page, const std::string& label, const std::string& boardValue) {
    std::vector<std::string> o;
    auto devices = [this] {
        std::vector<std::string> names{kWindowsSound};
        const Json known = audioDevices();
        for (const auto& d : known.asArray()) names.push_back(d.at("name").asString());
        return names;
    };
    if (label == "Show") o = {"Home", "Most recent project"};
    else if (label == "When opening a project") o = {"Show Open Project dialog", "Show Home"};
    else if (label == "Double-click" || label == "+ Ctrl" || label == "+ Alt") o = {"Open in place", "Open in new window", "Open in new tab"};
    else if (label == "Default sequence preset") o = sequencePresetNames();
    else if (label == "5.1 mixdown type") o = {"Front Only", "Front + Rear", "Front + LFE", "Front + Rear + LFE"};
    else if (label == "Device class") o = {"Windows Audio (WASAPI)"};
    else if (label == "Default output" || label == "Audio device") o = devices();
    else if (label == "Default input") {
        audioDevices();  // asks for both lists when they are old
        o = {"Default microphone"};
        std::lock_guard lk(m_devices->m);
        for (const auto& d : m_devices->inputs.asArray())
            if (!d.at("isVirtual").isBool() || !d.at("isVirtual").asBool()) o.push_back(d.at("name").asString());
    }
    else if (label == "Master clock") { for (const auto& d : devices()) o.push_back("Out: " + d); }
    else if (label == "I/O buffer size") o = {"128 samples", "256 samples", "512 samples", "1024 samples", "2048 samples"};
    else if (label == "Sample rate") o = {"44100 Hz", "48000 Hz", "96000 Hz"};
    else if (label == "Review links") o = {"Expire after 7 days", "Expire after 14 days", "Expire after 30 days", "Never expire"};
    else if (label == "Default font" || label == "Interface font" || label == "Numbers font") {
        o = {boardValue};
        for (const auto& f : interfaceFontChoices())
            if (f != boardValue) o.push_back(f);
    }
    else if (label == "Accent colour") {
        // The boards' amber is the default; the token blue is the other. A list, so another colour is one entry.
        o.clear();
        for (const auto& c : accentChoices()) o.push_back(c.label);
    }
    else if (label == "Paragraph direction") o = {"Automatic", "Right-to-left", "Left-to-right"};
    else if (label == "Indeterminate media timebase") o = {"23.976 fps", "24.00 fps", "25.00 fps", "29.97 fps", "30.00 fps", "50.00 fps", "59.94 fps", "60.00 fps"};
    else if (label == "Timecode") o = {"Use media source", "Generate from 00:00:00:00"};
    else if (label == "Frame count") o = {"Start at 0", "Start at 1", "Timecode conversion"};
    else if (label == "Optimise rendering for") o = {"Performance", "Memory"};
    else if (label == "Playback auto-scrolling") o = {"Page Scroll", "Smooth Scroll", "No Scroll"};
    else if (label == "Mouse scrolling") o = {"Horizontal", "Vertical"};
    else if (label == "Interface scale") o = {"System (Windows display scale)", "75 %", "80 %", "90 %", "110 %", "125 %", "150 %"};
    else if (label == "Interface language") o = {"English", "العربية"};
    else if (label == "Language" && page == "Transcription") o = {"Auto detect · English, Arabic", "English", "Arabic"};
    else if (page == "Labels") {  // the label names, as typed on this page
        for (int i = 0; i < 16; ++i) {
            const std::string k = prefKey(page, "Label " + std::to_string(i));
            if (m_prefs.contains(k)) o.push_back(m_prefs.at(k).asString());
        }
        for (const char* n : {"Violet", "Lavender", "Caribbean", "Cerulean", "Forest", "Mango", "Rose", "Iris"})
            if (std::find(o.begin(), o.end(), n) == o.end()) o.push_back(n);
    }
    // a value that only says what this computer has (a device) is put first when it is one of the choices
    if (std::find(o.begin(), o.end(), boardValue) == o.end() && !boardValue.empty() && o.empty()) o.push_back(boardValue);
    if (o.empty()) o.push_back(boardValue);
    return o;
}

// A board value that names the Mac, as it is on this computer.
std::string Editor::prefDefault(const std::string& page, const std::string& label, const std::string& boardValue) {
    if (label == "Accent colour") return accentChoices().front().label;  // the boards' amber
    if (label == "Device class") return "Windows Audio (WASAPI)";
    if (label == "Default output" || label == "Audio device" || label == "Master clock") {
        audioDevices();  // asked for now, so the list is there when it is opened
        return label == "Master clock" ? std::string("Out: ") + kWindowsSound : kWindowsSound;
    }
    if (label == "Default input") return "Default microphone";
    if (page == "Media Cache" && label == "Cache files") return (std::filesystem::path(m_host.settingsDir()) / "Media Cache").string();
    if (page == "Media Cache" && label == "Database") return (std::filesystem::path(m_host.settingsDir()) / "Media Cache" / "DB").string();
    if (label == "Large volume adjustment") return "6";
    if (label == "Step forward / back many frames") return "5";
    if (page == "Auto Save" && label == "Location") return (std::filesystem::path(m_host.documentsDir()) / "FilmDraft Pro" / "Auto Save").string();
    return boardValue;
}

std::vector<std::string> Editor::prefsPageControls(const std::string& page) {
    std::string name = "Prefs-";
    for (char ch : page)
        if (ch != ' ') name += ch;
    std::vector<std::string> out;
    auto b = loadBoard(m_paths.boards, name);
    if (!b) return out;
    static const char* kinds[] = {"header", "text", "choice", "field", "check", "radio", "slider", "button", "swatch", "bar"};
    for (const auto& w : parsePage(b.value()))
        out.push_back(std::string(kinds[w.kind]) + ":" + (w.kind == PrefWidget::Button ? w.value : w.label) + (w.on ? ":on" : ""));
    return out;
}

// A Preferences page opens when something on it changes the program: one control the code reads, or the theme selector
// on Appearance. A page where nothing does stays in the list, greyed, and says why on hover - it is never removed,
// because a page removed now has to be added back later, and it opens by itself the day one of its settings reaches
// something. Same rule for the rows inside a page: greyed with the reason, never hidden.
const char* Editor::prefPageWhy(const std::string& page) {
    // Sharper reasons where the missing thing is a whole capability rather than a setting nobody reads.
    static const std::map<std::string, const char*, std::less<>> kPageWhy{
        {"Capture", "The program does not record from a camera or a tape, so nothing on this page can act. Voice-overs take their microphone from Audio Hardware."},
        {"Collaboration", "There is no sharing or review service behind these settings yet."}};
    // Answered once: the boards and the code do not change while the program runs, and this is asked for all sixteen
    // pages on every paint.
    static std::map<std::string, std::string, std::less<>> cache;
    if (const auto it = cache.find(page); it != cache.end()) return it->second.c_str();
    if (page == "Appearance") return cache.emplace(page, "").first->second.c_str();  // the theme selector writes theme.txt
    for (const std::string& row : prefsPageControls(page)) {
        const auto colon = row.find(':');
        if (colon == std::string::npos) continue;
        const std::string kind = row.substr(0, colon);
        if (kind != "choice" && kind != "field" && kind != "check" && kind != "radio" && kind != "slider" &&
            kind != "swatch")
            continue;
        std::string label = row.substr(colon + 1);
        if (label.size() > 3 && label.compare(label.size() - 3, 3, ":on") == 0) label.resize(label.size() - 3);
        if (prefReadByCode(page + "/" + label)) return cache.emplace(page, "").first->second.c_str();
    }
    const auto it = kPageWhy.find(page);
    const std::string why =
        it == kPageWhy.end() ? "Nothing on this page changes the program yet: every setting here is stored and not read."
                             : std::string(it->second);
    return cache.emplace(page, why).first->second.c_str();
}

// Preferences > Labels: the sixteen labels - each its name and its colour, both to be changed - what a thing is when
// nobody chose for it, what a new track starts in, and sets of labels that are kept by a name.
namespace {
struct LabelKind {
    const char* name;
    int start;  // of the sixteen
};
constexpr LabelKind kLabelKinds[] = {{"Movie", 1}, {"Video", 1}, {"Audio", 3}, {"Still", 2}, {"Sequence", 5}, {"Graphic", 6}};
constexpr const char* kLabelNow = "Names and colours";
constexpr const char* kLabelSets = "Presets";

std::string hexOf(Color c) {
    char s[8];
    std::snprintf(s, sizeof s, "#%06X", unsigned(c.rgba >> 8));
    return s;
}
// The colour taken towards black (by < 0) or white, and its saturation times `sat`.
Color toned(Color c, float by, float sat) {
    const float mid = (float(c.r()) + float(c.g()) + float(c.b())) / 3;
    const auto one = [&](std::uint8_t v) {
        const float full = mid + (float(v) - mid) * sat;
        return std::uint32_t(std::lround(std::clamp(by < 0 ? full * (1 + by) : full + (255 - full) * by, 0.f, 255.f)));
    };
    return rgb(one(c.r()) << 16 | one(c.g()) << 8 | one(c.b()));
}
// The sets that come with the program: as they are, deeper, and softer.
Json startSet(float by, float sat) {
    Json all = Json::array();
    for (const auto& l : kLabelStarts) {
        Json one = Json::object();
        one["name"] = std::string(l.name);
        one["colour"] = hexOf(toned(l.clip, by, sat));
        all.push(std::move(one));
    }
    return all;
}
const std::pair<const char*, Json (*)()> kOwnSets[] = {
    {"Default", [] { return startSet(0, 1); }}, {"Deep", [] { return startSet(-0.35f, 1.35f); }}, {"Soft", [] { return startSet(0.18f, 0.75f); }}};
}  // namespace

int Editor::labelOf(const std::string& what) const {
    if (const int chosen = labelPref(what)) return chosen;
    for (const LabelKind& k : kLabelKinds)
        if (what == k.name) return k.start;
    return 1;
}
int Editor::labelOf(const MediaView& m) const {
    return m.label ? std::clamp(m.label, 1, int(std::size(kLabels))) : labelOf(m.still ? "Still" : !m.hasVideo ? "Audio" : m.hasAudio ? "Movie" : "Video");
}

Json Editor::labelSet() const {
    Json all = Json::array();
    for (const auto& l : kLabels) {
        Json one = Json::object();
        one["name"] = l.name;
        one["colour"] = hexOf(l.clip);
        all.push(std::move(one));
    }
    return all;
}

void Editor::setLabels(const Json& set) {
    m_prefs[prefKey("Labels", kLabelNow)] = set;
    applyLabels();
}

// The labels as Preferences has them. What cannot be read of one stays as it starts.
void Editor::applyLabels() {
    const Json& set = m_prefs.at(prefKey("Labels", kLabelNow));
    for (std::size_t i = 0; i < kLabels.size(); ++i) {
        kLabels[i] = {std::string(kLabelStarts[i].name), kLabelStarts[i].clip, kLabelStarts[i].wave};
        if (!set.isArray() || i >= set.size()) continue;
        const Json& one = set.asArray()[i];
        if (one.at("name").isString() && !one.at("name").asString().empty()) kLabels[i].name = one.at("name").asString();
        bool ok = false;
        const Color c = one.at("colour").isString() ? draftui::parseHexColor(one.at("colour").asString(), &ok) : Color{0};
        if (ok) kLabels[i].clip = c, kLabels[i].wave = toned(c, -0.5f, 1);
    }
    m_host.invalidate();
}

void Editor::paintLabelsPage(const Rect& card) {
    Dialog& d = *m_dialog;
    const float x = card.x + 206, edge = card.right() - 16, top = card.y + 54;
    text("LABEL COLOURS", {x, top, 190, 13}, 11, C::textFaint, 600);
    for (std::size_t i = 0; i < kLabels.size(); ++i) {
        const float y = top + 21 + float(i) * 28;
        const std::string key = "label:" + std::to_string(i);
        std::string& name = d.text[key];
        if (m_editId != "pref:" + key) name = kLabels[i].name;
        textField("pref:" + key, {x, y, 124, 24}, name);
        if (!name.empty() && name != kLabels[i].name) {
            Json set = labelSet();
            set.asArray()[i]["name"] = name;
            setLabels(set);
        }
        const Rect box{x + 132, y, 54, 24};
        const std::string id = "pref:" + key + ":colour";
        m_c->fillRoundRect(box, kSmall.radius, kLabels[i].clip);
        m_c->strokeRoundRect(box, kSmall.radius, hot(id) ? 2.f : 1.f, T(hot(id) ? ControlInk::inkOver : ControlInk::borderOver));
        auto& press = hit(box, id, Cursor::Hand);
        press.tip = "Change the colour";
        press.down = [this, i](const Mouse&) {
            const Color c = kLabels[i].clip;
            askOver([&] {
                pickFrom({c.r() / 255.0, c.g() / 255.0, c.b() / 255.0}, [this, i](const std::array<double, 3>& to) {
                    const auto part = [&](std::size_t k) { return std::uint32_t(std::lround(std::clamp(to[k], 0.0, 1.0) * 255)); };
                    Json set = labelSet();
                    set.asArray()[i]["colour"] = hexOf(rgb(part(0) << 16 | part(1) << 8 | part(2)));
                    setLabels(set);
                });
            });
        };
    }
    const float x2 = x + 218, labelW = 150, field = x2 + labelW + 8;
    const auto row = [&](const char* name, const char* key, int now, const char* none, float y) {
        const Rect r{field, y, edge - field, 24};
        const std::string id = std::string("pref:Labels/") + key;
        text(name, {x2, y + 5, labelW, 14}, 12, C::textMuted);
        auto& press = picker(id, r, now ? kLabels[std::size_t(now - 1)].name : none, true, now ? 20.f : 0.f);
        if (now) m_c->fillRoundRect({r.x + kSmall.edge, y + 6, 12, 12}, 2, kLabels[std::size_t(now - 1)].clip);
        press.down = [this, r, now, none, key = std::string(key)](const Mouse&) {
            const std::string c = menu(labelItems("pref:", now, none), r.x, r.bottom() + 2);
            if (c.rfind("pref:", 0) == 0) m_prefs[prefKey("Labels", key)] = double(std::stoi(c.substr(5)));
        };
    };
    float y = top;
    const auto header = [&](const char* s) {
        text(s, {x2, y, 300, 13}, 11, C::textFaint, 600);
        y += 21;
    };
    header("LABEL DEFAULTS");
    static constexpr std::pair<const char*, const char*> kRows[] = {{"Movie (audio and video)", "Movie"}, {"Video", "Video"}, {"Audio", "Audio"},
                                                                    {"Still image", "Still"}, {"Sequence", "Sequence"}, {"Graphic", "Graphic"}};
    for (const auto& [name, key] : kRows) row(name, key, labelOf(key), "Standard", y), y += 28;
    y += 12;
    header("NEW TRACKS");
    for (const auto& [name, key] : {std::pair{"Video tracks", "New video tracks"}, std::pair{"Audio tracks", "New audio tracks"}}) row(name, key, labelPref(key), "None", y), y += 28;
    y += 12;
    header("LABEL COLOUR PRESETS");
    // Which set these are: one of the program's, one that was kept, or neither.
    const Json& kept = m_prefs.at(prefKey("Labels", kLabelSets));
    const std::string now = labelSet().dump(0);
    std::string shown = "Custom";
    bool own = false;
    for (const auto& [name, make] : kOwnSets)
        if (make().dump(0) == now) shown = name;
    if (kept.isObject())
        for (const auto& [name, set] : kept.asObject())
            if (set.dump(0) == now) shown = name, own = true;
    const Rect r{x2, y, edge - x2, 24};
    picker("pref:Labels/preset", r, shown).down = [this, r, shown](const Mouse&) {
        std::vector<MenuItem> items;
        const auto add = [&](const std::string& name) {
            MenuItem it;
            it.label = it.command = name;
            it.checked = name == shown;
            items.push_back(it);
        };
        for (const auto& [name, make] : kOwnSets) add(name);
        if (const Json& mine = m_prefs.at(prefKey("Labels", kLabelSets)); mine.isObject())
            for (const auto& [name, set] : mine.asObject()) add(name);
        const std::string c = menu(items, r.x, r.bottom() + 2);
        if (c.empty()) return;
        for (const auto& [name, make] : kOwnSets)
            if (c == name) return setLabels(make());
        const Json set = m_prefs.at(prefKey("Labels", kLabelSets)).at(c);
        setLabels(set);
    };
    y += 32;
    auto tool = [&, at = x2](const char* id, const char* mark, const char* tip, bool can, std::function<void()> act) mutable {
        iconButton(std::string("pref:labels:") + id, mark, {at, y, 24, 24}, 14, can ? C::textMuted : C::textOff, can ? std::move(act) : nullptr);
        m_nextHits.back().tip = tip;
        at += 30;
    };
    tool("reset", "undo", "Reset the labels", shown != "Default", [this] { setLabels(startSet(0, 1)); });
    tool("save", "export", "Save these labels as a preset", true, [this] {
        askOver([this] {
            askText("Save Label Preset", "My labels", [this](const std::string& name) {
                if (name.empty()) return;
                Json all = m_prefs.at(prefKey("Labels", kLabelSets));
                if (!all.isObject()) all = Json::object();
                all[name] = labelSet();
                m_prefs[prefKey("Labels", kLabelSets)] = all;
            });
        });
    });
    tool("export", "import", "Export the labels to a file", true, [this] {
        const std::string path = m_host.saveFile("Export Label Colours", {{"Label colours", "*.json"}}, "json", "Label colours");
        if (!path.empty()) writeOwned(path, labelSet().dump(2) + "\n", "the label colours");
    });
    tool("import", "folder", "Import labels from a file", true, [this] {
        const auto files = m_host.openFiles("Import Label Colours", {{"Label colours", "*.json"}}, false);
        if (files.empty()) return;
        std::ifstream in(std::filesystem::path(std::u8string(files.front().begin(), files.front().end())), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        const auto set = Json::parse(ss.str());
        if (set && set.value().isArray() && set.value().size() > 0) setLabels(set.value());
        else m_host.ask("Import Label Colours", "There are no label colours in that file.", 1);
    });
    tool("delete", "trash", "Delete this preset", own, [this, shown] {
        Json all = m_prefs.at(prefKey("Labels", kLabelSets));
        all.asObject().erase(shown);
        m_prefs[prefKey("Labels", kLabelSets)] = all;
    });
}

void Editor::paintPrefsPage(const Rect& card, const std::string& page) {
    if (page == "Labels") return paintLabelsPage(card);
    std::string name = "Prefs-";
    for (char ch : page)
        if (ch != ' ') name += ch;
    auto& cache = m_prefBoards[page];
    if (!cache.loaded) {
        cache.loaded = true;
        if (auto b = loadBoard(m_paths.boards, name)) cache.widgets = std::make_shared<std::vector<PrefWidget>>(parsePage(b.value()));
    }
    const float ox = card.x - kCardX, oy = card.y - kCardY;
    if (!cache.widgets) {
        text(page, {card.x + 206, card.y + 60, 400, 16}, 13, C::textStrong, 600);
        text("There is no board for this page", {card.x + 206, card.y + 88, 400, 14}, 12, C::textOff);
        return;
    }
    // Appearance: the theme row the design has no slot for sits under the THEME header, so the rows below it move down
    // by one row on this page only. Nothing else on the page moves.
    const float themeShift = page == "Appearance" ? 106.f : 0.f;
    // Graphics gains the renderer choice the design has no row for, above the page's own rows; those move down one row
    // and nothing else on the page moves.
    const float renderShift = page == "Graphics" ? 31.f : 0.f;
    auto at = [&](const Rect& r) {
        return Rect{r.x + ox, r.y + oy + (r.y >= 227 ? themeShift : 0.f) + (r.y >= 100 ? renderShift : 0.f), r.w, r.h};
    };
    m_c->pushClip(card);  // a page draws inside its card, never over the dialog's edge
    if (page == "Graphics") {
        // Renderer: which path draws the picture. Automatic is what the program has always done (GPU when a device
        // exists, the processor otherwise); GPU forces the device path; Software only renders on the processor, which is
        // the way out when the graphics device is what goes wrong on a machine. The choice reaches the engine through
        // qd_render_set_backend, so it changes which path renders rather than being stored and ignored.
        // In the row the page's first one had, in the columns of the rows below it.
        const Rect slot{514 + ox, 100 + oy, 370, 24};
        text("Renderer", {286 + ox, 105 + oy, slot.x - 286 - ox - 8, 14}, 12, C::textMuted);
        const std::vector<std::string> opts{"Automatic", "GPU", "Software only"};
        const std::string cur = prefString("Graphics", "Renderer", "Automatic");
        const int idx = int(std::find(opts.begin(), opts.end(), cur) - opts.begin());
        int shown = idx >= 0 && idx < int(opts.size()) ? idx : 0;
        choiceField("pref:Graphics/Renderer", slot, opts, shown,
                    [this, opts](int i) {
                        if (i < 0 || i >= int(opts.size())) return;
                        m_prefs["Graphics/Renderer"] = opts[std::size_t(i)];
                        applyRenderBackend();
                    });
    }
    // Appearance: the board writes the accent as a fixed value under an old name. Here it is a choice, and the theme
    // is chosen in the row above it.
    const auto drawnHere = [&](const PrefWidget& w) {
        return page == "Appearance" && (w.kind == PrefWidget::Swatch || (w.kind == PrefWidget::Text && w.r.y > 220 && w.r.y < 240));
    };
    if (page == "Timeline") {  // rows the board has no place for, under its last one
        float y = 457 + oy;
        for (const auto& [label, start] : {std::pair{kFromStart, true}, std::pair{kPlayRendered, false}, std::pair{kFocusEdits, false}, std::pair{kRestoreTabs, true}}) {
            const std::string key = prefKey(page, label);
            bool on = prefBool(page, label, start);
            checkBox("pref:" + key, 286 + ox, y, on, label, true, [this, key](bool to) { m_prefs[key] = to; });
            y += 29;
        }
    }
    if (page == "Appearance") {
        const float cx = 514 + ox, labelW = cx - card.x - 212;
        text("Color Theme", {card.x + 206, 238 + oy, labelW, 14}, 12, C::text);
        float sx = cx;
        for (const auto& [name, id] : {std::pair{"Darkest", "darkest"}, std::pair{"Dark", "dark"}, std::pair{"Light", "light"}}) {
            const bool on = m_theme == id;
            // The program itself in small, in that theme's own colours: it is picked by its look, not by its name.
            const Rect seg{sx, 222 + oy, 64, 46};
            paintThemeCard(seg, id);
            const std::string hitId = std::string("pref:theme:") + id;
            if (on || hot(hitId)) m_c->strokeRoundRect({seg.x - 4, seg.y - 4, seg.w + 8, seg.h + 8}, 3, 2, T(on ? C::accent : C::pillRing));
            text(name, {seg.x - 8, seg.bottom() + 9, seg.w + 16, 14}, 12, on ? C::textStrong : C::text, 400, 1);
            hit({seg.x - 4, seg.y - 4, seg.w + 8, seg.h + 30}, hitId, Cursor::Hand).down = [this, id = std::string(id)](const Mouse&) { setTheme(id); };
            sx += seg.w + 18;
        }
        const std::string key = prefKey(page, "Accent colour"), now = prefString(page, "Accent colour", accentChoices().front().label);
        std::vector<std::string> opts;
        for (const auto& c : accentChoices()) opts.push_back(c.label);
        const auto at0 = std::find(opts.begin(), opts.end(), now);
        text("Accent colour", {card.x + 206, 302 + oy, labelW, 14}, 12, C::textMuted);
        int shown = at0 == opts.end() ? 0 : int(at0 - opts.begin());
        choiceField("pref:" + key, {cx, 297 + oy, 370, 24}, opts, shown, [this, key, opts](int i) {
            if (i < 0 || i >= int(opts.size())) return;
            m_prefs[key] = opts[std::size_t(i)];
            applyAccent();
        });
        const std::string soft = prefKey(page, "Reduce Contrast");
        bool softer = prefBool(page, "Reduce Contrast", false);
        checkBox("pref:" + soft, cx, 333 + oy, softer, "Reduce Contrast", true, [this, soft](bool on) { m_prefs[soft] = on; });
        const std::string sharp = prefKey(page, "Accessible colour contrast");
        bool sharper = prefBool(page, "Accessible colour contrast", false);
        checkBox("pref:" + sharp, cx + 170, 333 + oy, sharper, "Accessible colour contrast", true, [this, sharp](bool on) {
            m_prefs[sharp] = on;
            rebuildColors();
        });
    }
    Dialog& d = *m_dialog;
    (void)d;
    for (const auto& w : *cache.widgets) {
        if (drawnHere(w)) continue;
        const std::string key = prefKey(page, w.label);
        const Rect r = at(w.r);
        switch (w.kind) {
        case PrefWidget::Header: text(w.label, {r.x, r.y, 400, 13}, 11, C::textFaint, 600); break;
        case PrefWidget::Text: {
            // A figure at the end of its line grows back from the card's edge when it is wider than the board's sample.
            const std::string shown = liveText(page, w.label);
            const float end = card.right() - 16, x = std::min(r.x, end - std::ceil(measure(shown, w.size, w.weight)) - 1);
            text(shown, {std::max(x, card.x + 206), r.y, end - std::max(x, card.x + 206), w.size + 3}, w.size, w.colour, w.weight);
            break;
        }
        case PrefWidget::Choice: {
            const std::string why = prefWhyNot(key);
            const std::string def = prefDefault(page, w.label, w.value);
            if (!why.empty()) {
                text(w.label, {card.x + 206, r.y + 5, r.x - card.x - 212, 14}, 12, C::textOff);
                auto& h = picker("pref:" + key, r, prefString(page, w.label, def), false);
                h.tip = w.label;
                h.tipWhy = why;
                break;
            }
            text(w.label, {card.x + 206, r.y + 5, r.x - card.x - 212, 14}, 12, C::textMuted);
            auto opts = prefChoices(page, w.label, def);
            const std::string cur = prefString(page, w.label, def);
            if (std::find(opts.begin(), opts.end(), cur) == opts.end()) opts.insert(opts.begin(), cur);
            int idx = int(std::find(opts.begin(), opts.end(), cur) - opts.begin());
            choiceField("pref:" + key, r, opts, idx, [this, key, opts](int i) {
                if (i >= 0 && i < int(opts.size())) m_prefs[key] = opts[std::size_t(i)];
            });
            break;
        }
        case PrefWidget::Field: {
            if (const std::string why = prefWhyNot(key); !why.empty()) {
                text(w.label, {card.x + 206, r.y + 5, r.x - card.x - 212, 14}, 12, C::textOff);
                m_c->strokeRoundRect(r, kSmall.radius, kFieldBorder, T(ControlInk::border));
                text(prefString(page, w.label, prefDefault(page, w.label, w.value)), {r.x + kSmall.edge, r.y + 5, r.w - 2 * kSmall.edge, 14}, 12, C::textOff);
                auto& h = hit(r, "pref:" + key);
                h.tip = w.label;
                h.tipWhy = why;
                break;
            }
            if (w.label.rfind("Label ", 0) != 0 && w.label.rfind("Field ", 0) != 0)
                text(w.label, {card.x + 206, r.y + 5, r.x - card.x - 212, 14}, 12, C::textMuted);
            auto it = d.text.find(key);
            if (it == d.text.end()) it = d.text.emplace(key, prefString(page, w.label, prefDefault(page, w.label, w.value))).first;
            textField("pref:" + key, r, it->second);
            if (!m_prefs.contains(key) || m_prefs.at(key).asString() != it->second) m_prefs[key] = it->second;
            break;
        }
        case PrefWidget::Check: {
            bool v = prefBool(page, w.label, checkDefault(key, w.on));
            const std::string why = prefWhyNot(key);
            if (!why.empty()) {
                checkBox("pref:" + key, r.x, r.y, v, w.label, false, nullptr);
                auto& h = hit({r.x - 4, r.y - 4, card.right() - r.x, 22}, "pref:" + key);
                h.tip = w.label;
                h.tipWhy = why;
                break;
            }
            checkBox("pref:" + key, r.x, r.y, v, w.label, true, [this, key](bool on) {
                m_prefs[key] = on;
                if (key == "Timeline/Display out of sync indicators for unlinked clips") markSync();
            });
            break;
        }
        case PrefWidget::Radio: {
            // one radio group per page section: choosing one turns the others in the group off
            const std::string group = prefKey(page, "radio@" + std::to_string(int(w.r.x)));
            const std::string cur = m_prefs.contains(group) ? m_prefs.at(group).asString() : std::string();
            const bool on = cur.empty() ? w.on : cur == w.label;
            m_c->strokeRoundRect(on ? Rect{r.x + 2, r.y + 2, 10, 10} : Rect{r.x, r.y, 14, 14}, on ? 5.f : 7.f, on ? 4.f : 1.5f,
                                 T(on ? C::accent : C::textFaint));
            text(w.label, {r.x + 22, r.y, card.right() - r.x - 40, 14}, 12, C::text);
            hit({r.x - 2, r.y - 4, card.right() - r.x - 20, 22}, "pref:" + key, Cursor::Hand).down = [this, group, label = w.label](const Mouse&) {
                m_prefs[group] = label;
            };
            break;
        }
        case PrefWidget::Slider: {
            text(w.label, {card.x + 206, r.y - 5, r.x - card.x - 212, 14}, 12, C::textMuted);
            const double v = m_prefs.contains(key) && m_prefs.at(key).isNumber() ? m_prefs.at(key).asNumber() : w.amount;
            m_c->fillRoundRect(r, 2, T(C::sliderTrack));
            m_c->fillRoundRect({r.x, r.y, float(r.w * v), 4}, 2, T(C::accent));
            m_c->fillRoundRect({r.x + float(r.w * v) - 7, r.y - 5, 14, 14}, 7, T(C::textStrong));
            text(std::to_string(int(std::lround(v * 100))), {r.right() + 8, r.y - 5, card.right() - 16 - r.right() - 8, 13}, 11, C::accent, 400, 2);
            auto& slide = hit({r.x - 8, r.y - 8, r.w + 16, 20}, "pref:" + key, Cursor::Hand);
            slide.dbl = [this, key](const Mouse&) {  // back to what it starts from
                m_prefs.asObject().erase(key);
                rebuildColors();
            };
            slide.down = [this, r, key](const Mouse& m) {
                auto set = [this, r, key](const Mouse& mm) {
                    m_prefs[key] = std::clamp(double(mm.x - r.x) / r.w, 0.0, 1.0);
                    rebuildColors();  // it is seen while it is looked for
                };
                set(m);
                startDrag(set, nullptr, Cursor::Hand);
            };
            break;
        }
        case PrefWidget::Bar: {  // Memory: the part of this computer's RAM the Draft Space apps may use
            const double total = installedRamGB(), reserved = std::min(std::atof(prefString("Memory", "RAM reserved for other apps", "16").c_str()), total * 0.75);
            const double k = total > 0 ? std::clamp((total - reserved) / total, 0.0, 1.0) : w.amount;
            m_c->fillRect(r, T(C::sliderTrack));
            m_c->fillRect({r.x, r.y, float(r.w * k), r.h}, T(C::accent));
            break;
        }
        case PrefWidget::Swatch: m_c->fillRoundRect(r, 3, w.colour == rgb(0xF0A34A) ? T(C::accent) : w.colour); break;
        case PrefWidget::Button: {
            std::function<void()> act;
            if (w.value == "Browse…") {
                // the field on the same row takes the folder
                std::string fieldKey;
                for (const auto& f : *cache.widgets)
                    if (f.kind == PrefWidget::Field && within(f.r.y, w.r.y, 1)) fieldKey = prefKey(page, f.label);
                if (!fieldKey.empty())
                    act = [this, fieldKey] {
                        const std::string folder = m_host.chooseFolder("Choose a folder", m_dialog->text[fieldKey]);
                        if (!folder.empty()) {
                            m_dialog->text[fieldKey] = folder;
                            m_prefs[fieldKey] = folder;
                        }
                    };
            } else if (w.value == "Delete…" && page == "Media Cache") {
                act = [this] {
                    if (m_host.ask("Delete Media Cache Files", "The waveforms are measured again the next time they are shown. Delete them now?", 2, {"Delete", "Cancel"}) != 0) return;
                    m_waves.clear();
                    tidyCache(true);
                };
            } else if (w.value == "Play test tone") {
                act = [] { std::thread([] { (void)qd_audio_sync_measure_json(1.0, 0); }).detach(); };
            }
            if (!w.label.empty() && r.x - card.x > 220) text(w.label, {card.x + 206, r.y + 5, r.x - card.x - 212, 14}, 12, C::textMuted);
            if (act) {
                dialogButton("pref:btn:" + key + w.value, r, w.value, false, act);
            } else {  // what the engine cannot do yet is shown, not offered
                m_c->fillRoundRect(r, 12, T(C::control));
                text(w.value, r, 12, C::textOff, 400, 1);
            }
            break;
        }
        }
    }
    m_c->popClip();
}

}  // namespace fd
