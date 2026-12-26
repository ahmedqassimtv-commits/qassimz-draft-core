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
#include "draftui/Controls.h"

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

namespace {
struct Family {
    const char *mark, *app;
    bool open;
};
// The ones that hold pictures and sound in memory, in the order an editor knows from there.
constexpr Family kFamily[] = {{"app-motiondraft", "MotionDraft Pro", false}, {"app-filmdraft", "FilmDraft Pro", true}, {"app-draftencoder", "DraftEncoder", false},
                              {"app-fotodraft", "FotoDraft", false}, {"app-audiodraft", "AudioDraft", false}};
}  // namespace

// A board's sample figure as it is on this computer (installed RAM, the media cache's size).
double Editor::reservedRam() const {
    const double total = installedRamGB(), most = std::max(1.0, std::floor(total * 0.8)), own = std::atof(prefString("Memory", "RAM reserved for other apps", "").c_str());
    return std::clamp(own > 0 ? own : std::round(total * 5 / 16), std::min(1.0, most), most);  // nobody said: five of sixteen
}

// The programs that are chosen share what is left of the memory in equal parts; this one is always among them. Optimised
// for memory, it keeps half of its part for pictures and leaves the rest free while it renders.
double Editor::ownRam() const {
    int share = 1;
    for (const Family& f : kFamily) share += !f.open && prefBool("Memory", std::string("With ") + f.app, false);
    return std::max(0.5, installedRamGB() - reservedRam()) / share;
}

void Editor::applyMixdown() {
    const std::string how = prefString("Audio", "5.1 mixdown type", "Front + Rear + LFE");
    qd_mixdown_set(how == "Front Only" ? 0 : how == "Front + Rear" ? 1 : how == "Front + LFE" ? 2 : 3);
}

void Editor::applyMemory() {
    const bool asked = !prefString("Memory", "RAM reserved for other apps", "").empty(), sparing = prefString("Memory", "Optimise rendering for", "Performance") == "Memory";
    const bool alone = ownRam() >= installedRamGB() - reservedRam() - 1e-6;
    qd_memory_share_set(!asked && !sparing && alone ? 0 : ownRam() * (sparing ? 0.5 : 1.0));
}

std::string Editor::liveText(const std::string& page, const std::string& s) {
    if (page == "Memory") {
        const double total = installedRamGB(), reserved = reservedRam();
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
    if (page == "Playback" && label == "Audio device") return "Audio Hardware/Default output";  // one device, wherever it is chosen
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

// How large the cache may grow when nobody said: a tenth of the disk it is on, in GB.
int Editor::cacheLimit() const {
    std::error_code ec;
    auto at = pathOf(cacheDir());
    while (!at.empty() && !std::filesystem::exists(at, ec) && at.has_parent_path() && at.parent_path() != at) at = at.parent_path();
    const auto disk = std::filesystem::space(at, ec);
    return ec ? 10 : std::max(1, int(disk.capacity / 10 >> 30));
}

// Preferences > Media Cache: what nobody has used for so many days goes, or the oldest until the rest is under the limit
// that was set. Only what the program itself measured into its own folder, and all of it can be measured again.
void Editor::tidyCache(bool all) {
    const std::string rule = prefString("Media Cache", "radio@286", "Delete cache files older than");
    if (!all && rule == "Do not delete cache files automatically") return;
    const std::uintmax_t limit = std::uintmax_t(std::max(1.0, std::atof(prefString("Media Cache", "Cache limit", std::to_string(cacheLimit())).c_str()))) << 30;
    const double days = std::max(1.0, std::atof(prefString("Media Cache", "Field 7", "90").c_str()));
    m_background.run([dir = pathOf(cacheDir()) / "Waveforms", all, days, limit, bySize = rule.rfind("Delete oldest", 0) == 0] {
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
        for (const File& f : files) {
            if (!(all || (bySize ? total > limit : f.at < old))) break;  // oldest first: the rest stay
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
    "General/Double-click",
    "Media/Indeterminate media timebase",
    "General/+ Ctrl",
    "General/+ Alt",
    "General/When opening a project",
    "Audio/Automatch time",
    "Audio/5.1 mixdown type",
    "Audio/Large volume adjustment",
    "Playback/Preroll",
    "Playback/Postroll",
    "Playback/Disable video output when in background",
    "Playback/Transmit to",
    "Playback/Audio device",
    "Playback/Step forward / back many frames",
    "Timeline/Audio transition",
    "Timeline/Mouse scrolling",
    "Timeline/Snap playhead in Timeline when Snap is enabled",
    "Timeline/Show clip mismatch warning dialog",
    "Timeline/Display out of sync indicators for unlinked clips",
    "Timeline/Rectify audio waveforms",
    "Trim/Large trim offset",
    "Trim/Show trim view in Program monitor while trimming",
    "Trim/Allow selection tool to choose Roll and Ripple trims without modifier key",
    "Trim/Play around edit after trim",
    "Media Cache/Do not delete cache files automatically",
    "Media Cache/Delete cache files older than",
    "Media Cache/Field 7",
    "Media Cache/Delete oldest cache files when cache exceeds",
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
    "General/Show events indicator",
    "Graphics/Show safe margins when a text layer is selected",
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
    "Appearance/Use Vazirmatn for Arabic text",
    "General/Render audio when rendering video",
    "Memory/Optimise rendering for",
    "Media/Default media scaling"};

// Controls that cannot work, with the reason shown on hover. Key: page/label, exactly as the board writes the row.
const std::map<std::string, const char*, std::less<>> kWhyNot{
    {"Appearance/Brightness", "The theme and Accessible colour contrast decide it."},  // these three are not on the page
    {"Appearance/Interactive controls", "The theme and Accessible colour contrast decide it."},
    {"Appearance/Focus indicators", "The theme and Accessible colour contrast decide it."},
    {"General/Display colour management settings", "The colour settings of a sequence are always shown in Sequence Settings."},
    {"Audio/Mute input during timeline recording", "The microphone is never played back while it records, so there is nothing to mute."},
    {"Audio/Maintain pitch while shuttling", "At other speeds than its own the sound goes up and down with the speed."},
    {"Audio/Audio editor", "Sound is edited here, in Essential Sound and the mixer. No other program is started."},
    {"Auto Save/Save backup project to cloud", "Projects are kept on this computer. There is no cloud folder to save to yet."},
    {"Media/Timecode", "The Source monitor counts from the file's first frame."},
    {"Media/Frame count", "Frames are counted from 0."},
    {"Media/Write XMP ID to files on import", "The program never writes into the files you import."},
    {"Media/Enable clip and XMP metadata linking", "The program never writes into the files you import."},
    {"Media/Include captions on import", "Captions come in from their own file: File > Import."},
    {"Media/Allow duration to change on refresh", "A file that got shorter or longer is read again as it is now."},
    {"Media/Enable accelerated Intel H.264 decoding", "The program takes the fastest decoder the computer has by itself, whoever made it."},
    {"Media Cache/Database", "What is in the cache is read from the cache folder itself; there is no second file."},
    {"Playback/Pause media encoder queue during playback", "An export runs on its own and gives way to playback by itself."},
    {"Playback/Use frame-accurate scrubbing", "Scrubbing always shows the frame under the playhead."},
    {"Trim/Audio large trim offset", "Trims go by whole frames of the sequence, sound included."},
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
    draftui::reduceMotion(prefBool("Appearance", "Reduce motion", false));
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
    m_trackHeights.clear();
    if (const Json& own = m_prefs.at(prefKey("Timeline view", "Tracks by themselves")); own.isObject())
        for (const auto& [id, h] : own.asObject()) m_trackHeights[std::strtoull(id.c_str(), nullptr, 10)] = std::clamp(float(h.asNumber(1)), 0.6f, 6.f);
    applyInterfaceFonts();
    applyLabels();
    applyAccent();
    m_host.interfaceScaleChanged();
}

void Editor::keepTrackHeights() {
    m_prefs[prefKey("Timeline view", "Picture tracks' height")] = double(m_videoHeight);
    m_prefs[prefKey("Timeline view", "Sound tracks' height")] = double(m_audioHeight);
    Json own = Json::object();
    if (m_trackHeights.size() > 400) m_trackHeights.clear();  // of projects long gone
    for (const auto& [id, h] : m_trackHeights) own[std::to_string(id)] = double(h);
    m_prefs[prefKey("Timeline view", "Tracks by themselves")] = std::move(own);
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
    else if (label == "Default media scaling") o = {"Set to frame size", "None"};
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
        const Rect box{m_c->onPixel(x + 132), m_c->onPixel(y + 1), 54, 22};
        const std::string id = "pref:" + key + ":colour";
        // The colour alone, to its very edge: a light line drawn over the rim mixes with it and looks out of focus.
        m_c->fillRoundRect(box, 3, kLabels[i].clip);
        if (hot(id)) m_c->strokeRoundRect({box.x - 3, box.y - 3, box.w + 6, box.h + 6}, 5, 1, T(ControlInk::inkOver));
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
        if (now) draftui::drawColourSquare(*m_c, r.x + kSmall.edge, r.y + r.h / 2, 12, kLabels[std::size_t(now - 1)].clip);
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

// ---------------------------------------------------------------- the pages
// Each page in the order an editor knows it: a line is a name, its control and its unit; ticks stand under one another;
// what belongs together is in a box with its name in the line. The controls themselves - what they hold, what they start
// from, whether they can work - are the board's; a control no list names is put at the end of its page, never lost.
namespace {
struct PrefRow {
    enum Kind { Line, Tick, Pick, Press, Box, End, Note, Themes, Accent, Contrast, Renderer, Installed, Reserved, Ram, Outputs, Own } kind;
    std::string name;
    const char* unit = "";
    const char* more = "";  // Pick: the field that stands in the same line. Line: the button after it. Press: its name
};
using R = PrefRow;
const std::map<std::string, std::vector<PrefRow>, std::less<>>& prefPages() {
    static const std::map<std::string, std::vector<PrefRow>, std::less<>> pages{
        {"General",
         {{R::Line, "Show"}, {R::Line, "When opening a project"}, {R::Line, "Default sequence preset"},
          {R::Box, "Bins"}, {R::Line, "Double-click"}, {R::Line, "+ Ctrl"}, {R::Line, "+ Alt"}, {R::End, ""},
          {R::Tick, "Show events indicator"}, {R::Tick, "Show tool tips"}, {R::Tick, "Render audio when rendering video"}, {R::Tick, "Display colour management settings"}}},
        {"Appearance",
         {{R::Themes, ""}, {R::Contrast, "Accessible colour contrast"},
          {R::Accent, "Accent colour"}, {R::Line, "Interface scale"}, {R::Line, "Interface language"},
          {R::Tick, "Right-to-left panel layout"}, {R::Tick, "Use Vazirmatn for Arabic text"}, {R::Own, "Reduce Contrast"}, {R::Own, "Reduce motion"}}},
        {"Audio",
         {{R::Line, "Automatch time", "seconds"}, {R::Line, "5.1 mixdown type"}, {R::Line, "Large volume adjustment", "dB"},
          {R::Tick, "Play audio while scrubbing"}, {R::Tick, "Maintain pitch while shuttling"}, {R::Tick, "Mute input during timeline recording"},
          {R::Box, "External editor"}, {R::Line, "Audio editor"}, {R::End, ""}, {R::Press, "Audio Plug-in Manager…"}}},
        {"Audio Hardware",
         {{R::Line, "Device class"}, {R::Line, "Default input"}, {R::Line, "Default output"}, {R::Line, "Master clock"}, {R::Line, "I/O buffer size"}, {R::Line, "Sample rate"},
          {R::Press, "Play test tone", "", "Test"}, {R::Press, "Output Mapping…", "", "Output mapping"}}},
        {"Auto Save",
         {{R::Box, "Projects"}, {R::Tick, "Automatically save projects"}, {R::Line, "Save every", "minutes"}, {R::Line, "Keep versions"},
          {R::Tick, "Save backup project to cloud"}, {R::Tick, "Auto Save also saves the current project"}, {R::Line, "Location", "", "Browse…"}, {R::End, ""}}},
        {"Graphics",
         {{R::Box, "Picture"}, {R::Renderer, "Renderer"}, {R::End, ""},
          {R::Box, "Text"}, {R::Line, "Text engine"}, {R::Line, "Default font"}, {R::Line, "Default size", "px"}, {R::Line, "Paragraph direction"},
          {R::Tick, "Install fonts used in templates automatically"}, {R::Tick, "Show safe margins when a text layer is selected"}, {R::End, ""}}},
        {"Media",
         {{R::Line, "Default media scaling"}, {R::Line, "Indeterminate media timebase"}, {R::Line, "Timecode"}, {R::Line, "Frame count"}, {R::Tick, "Write XMP ID to files on import"},
          {R::Tick, "Enable clip and XMP metadata linking"}, {R::Tick, "Include captions on import"}, {R::Tick, "Allow duration to change on refresh"},
          {R::Tick, "Enable accelerated Intel H.264 decoding"}}},
        {"Media Cache",
         {{R::Box, "Media cache files"}, {R::Line, "Cache files", "", "Browse…"}, {R::Press, "Delete…", "", "Remove media cache files"}, {R::End, ""},
          {R::Box, "Media cache database"}, {R::Line, "Database", "", "Browse…"}, {R::End, ""},
          {R::Box, "Media cache management"}, {R::Pick, "Do not delete cache files automatically"}, {R::Pick, "Delete cache files older than", "days", "Field 7"},
          {R::Pick, "Delete oldest cache files when cache exceeds", "GB", "Cache limit"}, {R::Note, "Using "},
          {R::End, ""}}},
        {"Memory", {{R::Installed, "Installed RAM"}, {R::Reserved, "RAM reserved for other apps", "GB"}, {R::Ram, "RAM available for"},
          {R::Line, "Optimise rendering for"}}},
        {"Playback",
         {{R::Line, "Preroll", "seconds"}, {R::Line, "Postroll", "seconds"}, {R::Line, "Step forward / back many frames", "frames"},
          {R::Tick, "Pause media encoder queue during playback"}, {R::Tick, "Use frame-accurate scrubbing"}, {R::Own, Editor::kTransmit},
          {R::Line, "Audio device"}, {R::Outputs, "Monitors", "", "Transmit to"}, {R::Tick, "Disable video output when in background"}}},
        {"Timeline",
         {{R::Line, "Video transition", "seconds"}, {R::Line, "Audio transition", "seconds"}, {R::Line, "Still image", "seconds"}, {R::Line, "Playback auto-scrolling"}, {R::Line, "Mouse scrolling"},
          {R::Own, Editor::kFocusEdits}, {R::Tick, "Snap playhead in Timeline when Snap is enabled"}, {R::Own, Editor::kFromStart}, {R::Tick, "Display out of sync indicators for unlinked clips"},
          {R::Own, Editor::kPlayRendered}, {R::Tick, "Show clip mismatch warning dialog"}, {R::Tick, "Rectify audio waveforms"}, {R::Own, Editor::kRestoreTabs}}},
        {"Trim",
         {{R::Line, "Large trim offset", "frames"}, {R::Line, "Audio large trim offset", "ms"}, {R::Tick, "Allow selection tool to choose Roll and Ripple trims without modifier key"},
          {R::Tick, "Show trim view in Program monitor while trimming"}, {R::Tick, "Play around edit after trim"}}},
        {"Transcription",
         {{R::Box, "Language"}, {R::Line, "Language"}, {R::Line, "Processing"}, {R::Tick, "Transcribe on import"}, {R::Tick, "Recognise different speakers"}, {R::Tick, "Mark filler words"}, {R::End, ""},
          {R::Box, "Captions"}, {R::Line, "Caption line length", "characters"}, {R::Line, "Caption duration", "seconds"}, {R::End, ""}}}};
    return pages;
}
}  // namespace

void Editor::paintPrefsPage(const Rect& card, const std::string& page) {
    // Where a page is drawn: beside the list of pages, over the row of buttons.
    const Rect room{card.x + 250, card.y + 41, card.w - 250, card.h - 41 - 58};
    if (page == "Labels") return paintLabelsPage({card.x + 44, card.y, card.w - 44, card.h});
    std::string name = "Prefs-";
    for (char ch : page)
        if (ch != ' ') name += ch;
    auto& cache = m_prefBoards[page];
    if (!cache.loaded) {
        cache.loaded = true;
        if (auto b = loadBoard(m_paths.boards, name)) cache.widgets = std::make_shared<std::vector<PrefWidget>>(parsePage(b.value()));
    }
    const auto listed = prefPages().find(page);
    if (!cache.widgets || listed == prefPages().end()) {
        text("There is nothing to set on this page yet", {room.x, room.y + 16, 400, 14}, 12, C::textOff);
        return;
    }
    const auto& widgets = *cache.widgets;
    const auto of = [&](const std::string& what, bool button = false) -> const PrefWidget* {
        const auto it = std::ranges::find_if(widgets, [&](const PrefWidget& w) {
            if (button) return w.kind == PrefWidget::Button && w.value == what;
            return w.label == what && w.kind != PrefWidget::Header && w.kind != PrefWidget::Text && w.kind != PrefWidget::Button;
        });
        return it == widgets.end() ? nullptr : &*it;
    };
    std::vector<PrefRow> rows = listed->second;
    for (const PrefWidget& w : widgets) {  // what the list above forgot
        const PrefRow::Kind kind = w.kind == PrefWidget::Choice || w.kind == PrefWidget::Field ? R::Line : w.kind == PrefWidget::Check ? R::Tick : R::End;  // the board's sliders are left out: a theme is chosen whole
        if (kind == R::End || w.label.empty()) continue;
        if (std::ranges::none_of(rows, [&](const PrefRow& r) { return r.name == w.label || w.label == r.more; })) rows.push_back({kind, w.label});
    }

    constexpr float kLine = 34, kTick = 24, kInset = 10, kTitle = 24, kFoot = 18, kLabelGap = 8;
    // A name the board keeps short is said in full here; what is kept in the settings is the board's.
    const auto full = [](const std::string& what) -> std::string {
        return what == "Show" ? "At startup" : what == "Audio device" ? "Primary audio device" : what == "Reduce Contrast" ? "Softer sound waves in the timeline" : what;
    };
    const auto caption = [this, full](const PrefRow& r) { return shownText(r.kind == R::Press ? r.more : full(r.name)) + (r.kind == R::Ram ? "" : ":"); };
    float column = 0;  // where the controls begin: after the longest of the names
    for (const PrefRow& r : rows)
        if (r.kind == R::Line || r.kind == R::Accent || r.kind == R::Renderer || r.kind == R::Installed || r.kind == R::Reserved || r.kind == R::Ram || (r.kind == R::Press && *r.more)) column = std::max(column, measure(caption(r), 12));
    column = std::ceil(std::min(column, 250.f));
    const float wide = room.w - 20, noteW = wide - 2 * kInset;
    const auto wrapped = [&](const std::string& s) {  // the lines a note takes
        std::vector<std::string> out(1);
        std::stringstream in(s);
        for (std::string word; in >> word;) {
            const std::string longer = out.back().empty() ? word : out.back() + " " + word;
            if (!out.back().empty() && measure(longer, 12) > noteW) out.push_back(word);
            else out.back() = longer;
        }
        return out;
    };
    const auto noteOf = [&](const PrefRow& r) {
        for (const PrefWidget& w : widgets)
            if (w.kind == PrefWidget::Text && w.label.rfind(r.name, 0) == 0) return liveText(page, w.label);
        return shownText(r.name);
    };
    const auto height = [&](const PrefRow& r) -> float {
        switch (r.kind) {
        case R::Tick: case R::Own: return kTick;
        case R::Pick: return *r.more ? 28.f : kTick;
        case R::Box: return kTitle;
        case R::End: return kFoot;
        case R::Note: return 17.f * float(wrapped(noteOf(r)).size()) + 5;
        case R::Themes: return 92;
        case R::Contrast: return 40;
        case R::Outputs: return 196;
        case R::Installed: case R::Reserved: return 24;
        default: return kLine;
        }
    };
    const auto apart = [&](std::size_t i) { return i && rows[i].kind == R::Box && rows[i - 1].kind != R::End ? 12.f : 0.f; };  // a box keeps off what is over it
    float all = 32;
    for (std::size_t i = 0; i < rows.size(); ++i) all += height(rows[i]) + apart(i);
    float& scroll = m_prefScroll;
    const float most = std::max(0.f, all - room.h);
    scroll = std::clamp(scroll, 0.f, most);
    auto& ground = hit(room, "pref:page");
    ground.container = true;
    ground.wheel = [this, most](float n, unsigned) { m_prefScroll = std::clamp(m_prefScroll - n * 48, 0.f, most); };
    m_c->pushClip(room);
    const std::size_t firstHit = m_nextHits.size();

    Dialog& d = *m_dialog;
    float y = room.y + 16 - scroll, x = room.x, right = room.x + wide;
    const auto label = [&](const PrefRow& r, bool can) { ownText(caption(r), {x, y + 5, column, 14}, 12, can ? C::text : C::textOff, 400, 2); };
    const auto refuse = [&](const std::string& what, const std::string& why) {
        m_nextHits.back().tip = what;
        m_nextHits.back().tipWhy = why;
    };
    const auto fieldText = [&](const std::string& key, const std::string& start) -> std::string& {
        auto it = d.text.find(key);
        if (it == d.text.end()) it = d.text.emplace(key, m_prefs.contains(key) && m_prefs.at(key).isString() ? m_prefs.at(key).asString() : start).first;
        return it->second;
    };
    const auto keep = [&](const std::string& key, const std::string& now) {
        if (!m_prefs.contains(key) || m_prefs.at(key).asString() != now) m_prefs[key] = now;
    };
    const auto tick = [&](const std::string& what, bool start) {
        const std::string key = prefKey(page, what), why = prefWhyNot(key);
        bool on = prefBool(page, what, start);
        if (!why.empty()) {
            checkBox("pref:" + key, x, y, on, what, false, nullptr);
            hit({x - 4, y - 4, right - x, 22}, "pref:" + key);
            refuse(what, why);
            return;
        }
        checkBox("pref:" + key, x, y, on, full(what), true, [this, key](bool to) {
            m_prefs[key] = to;
            if (key == "Timeline/Display out of sync indicators for unlinked clips") markSync();
        });
    };
    const auto choice = [&](const std::string& id, const std::vector<std::string>& opts, int at, float cx, std::function<void(int)> set) {
        float w = 139;
        for (const std::string& o : opts) w = std::max(w, pickerWidth(shownText(o), 24));
        int shown = at;
        choiceField(id, {cx, y, std::min(w, right - cx), 24}, opts, shown, std::move(set));
        return cx + std::min(w, right - cx);
    };
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const PrefRow& r = rows[i];
        const float cx = x + column + kLabelGap;
        y += apart(i);
        switch (r.kind) {
        case R::Box: {
            float tall = 0;
            for (std::size_t k = i; k < rows.size() && rows[k].kind != R::End; ++k) tall += height(rows[k]);
            const std::string title = shownText(r.name);
            const Rect box{x, y, wide, tall + 4};
            m_c->strokeRoundRect(box, 4, 1, T(ControlInk::border));
            m_c->fillRect({box.x + 9, y - 1, std::ceil(measure(title, 12)) + 8, 3}, T(ControlInk::popover));  // the name stands in the line
            ownText(title, {box.x + 13, y - 7, wide - 30, 14}, 12, C::text);
            x += kInset;
            right -= kInset;
            break;
        }
        case R::End:
            if (x > room.x) x -= kInset, right += kInset;
            break;
        case R::Line: {
            const PrefWidget* w = of(r.name);
            if (!w) break;
            const std::string key = prefKey(page, w->label), why = prefWhyNot(key), start = prefDefault(page, w->label, w->value);
            const PrefWidget* after = *r.more ? of(r.more, true) : nullptr;
            label(r, why.empty());
            float end = cx;
            if (w->kind == PrefWidget::Choice) {
                auto opts = prefChoices(page, w->label, start);
                const std::string cur = prefString(page, w->label, start);
                if (std::ranges::find(opts, cur) == opts.end()) opts.insert(opts.begin(), cur);
                if (!why.empty()) {
                    const float cw = std::min(right - cx, std::max(139.f, pickerWidth(shownText(cur), 24)));
                    picker("pref:" + key, {cx, y, cw, 24}, cur, false);
                    refuse(w->label, why);
                    end = cx + cw;
                } else {
                    end = choice("pref:" + key, opts, int(std::ranges::find(opts, cur) - opts.begin()), cx, [this, key, opts](int to) {
                        if (to >= 0 && to < int(opts.size())) m_prefs[key] = opts[std::size_t(to)];
                    });
                }
            } else {
                const float fw = after ? right - cx - 78 : 80;  // a folder takes the line, a figure what a figure needs
                const Rect f{cx, y, fw, 24};
                if (!why.empty()) {
                    m_c->strokeRoundRect(f, kSmall.radius, kFieldBorder, T(ControlInk::border));
                    text(prefString(page, w->label, start), {f.x + kSmall.edge, f.y + 5, f.w - 2 * kSmall.edge, 14}, 12, C::textOff);
                    hit(f, "pref:" + key);
                    refuse(w->label, why);
                } else {
                    std::string& now = fieldText(key, prefString(page, w->label, start));
                    textField("pref:" + key, f, now);
                    keep(key, now);
                }
                end = f.right();
                if (after) {
                    const auto browse = [this, key] {
                        const std::string folder = m_host.chooseFolder("Choose a folder", m_dialog->text[key]);
                        if (!folder.empty()) m_dialog->text[key] = folder, m_prefs[key] = folder;
                    };
                    dialogButton("pref:btn:" + key, {right - 70, y, 70, 24}, after->value, false, why.empty() ? std::function<void()>(browse) : nullptr);
                }
            }
            if (*r.unit) text(r.unit, {end + 12, y + 5, 90, 14}, 12, why.empty() ? C::text : C::textOff);
            break;
        }
        case R::Tick: {
            const PrefWidget* w = of(r.name);
            tick(r.name, checkDefault(prefKey(page, r.name), w && w->on));
            break;
        }
        case R::Own: tick(r.name, r.name == kFromStart || r.name == kRestoreTabs || r.name == kTransmit); break;
        case R::Pick: {
            const PrefWidget* w = of(r.name);
            if (!w) break;
            const std::string group = prefKey(page, "radio@" + std::to_string(int(w->r.x))), cur = m_prefs.contains(group) ? m_prefs.at(group).asString() : std::string();
            const bool on = cur.empty() ? w->on : cur == w->label;
            radio("pref:" + prefKey(page, w->label), x, y + (*r.more ? 5 : 0), on, w->label, [this, group, l = w->label] { m_prefs[group] = l; });
            if (*r.more) {
                const std::string key = prefKey(page, r.more);
                const float fx = x + 22 + std::ceil(measure(shownText(w->label), 12)) + 12;
                std::string& now = fieldText(key, std::string_view(r.more) == "Cache limit" ? std::to_string(cacheLimit()) : prefDefault(page, r.more, "90"));
                textField("pref:" + key, {fx, y, 80, 24}, now);
                keep(key, now);
                text(r.unit, {fx + 92, y + 5, 60, 14}, 12, C::text);
            }
            break;
        }
        case R::Press: {
            const PrefWidget* w = of(r.name, true);
            if (!w) break;
            std::function<void()> act;
            if (r.name == "Delete…")
                act = [this] {
                    if (m_host.ask("Delete Media Cache Files", "The waveforms are measured again the next time they are shown. Delete them now?", 2, {"Delete", "Cancel"}) != 0) return;
                    m_waves.clear();
                    tidyCache(true);
                };
            else if (r.name == "Play test tone") act = [] { std::thread([] { (void)qd_audio_sync_measure_json(1.0, 0); }).detach(); };
            const bool named = *r.more != 0;
            if (named) label(r, act != nullptr);
            const Rect at{named ? cx : x, y, std::ceil(measure(shownText(w->value), 12, 500)) + 20, 24};
            const bool can = act != nullptr;
            dialogButton("pref:btn:" + prefKey(page, w->label) + w->value, at, w->value, false, std::move(act));
            if (!can) refuse(w->value, page == "Audio" ? "Sound plug-ins (VST3, CLAP) are not loaded yet." : prefWhyNot("Audio Hardware/Output mapping"));
            break;
        }
        case R::Note: {
            float line = y;
            for (const std::string& s : wrapped(noteOf(r))) ownText(s, {x, line, noteW, 15}, 12, C::textMuted), line += 17;
            break;
        }
        case R::Themes: {
            // The program itself in small, in each theme's own colours: it is picked by its look, not by its name.
            const std::string title = shownText("Colour theme");
            ownText(title, {x, y + 20, 100, 14}, 12, C::text);
            float sx = x + std::ceil(measure(title, 12)) + 14;
            for (const auto& [shown, id] : {std::pair{"Darkest", "darkest"}, std::pair{"Dark", "dark"}, std::pair{"Light", "light"}}) {
                const bool on = m_theme == id;
                const Rect seg{sx, y + 4, 64, 46};
                paintThemeCard(seg, id);
                const std::string hitId = std::string("pref:theme:") + id;
                if (on || hot(hitId)) m_c->strokeRoundRect({seg.x - 4, seg.y - 4, seg.w + 8, seg.h + 8}, 3, 2, T(on ? C::accent : C::pillRing));
                text(shown, {seg.x - 8, seg.bottom() + 9, seg.w + 16, 14}, 12, on ? C::textStrong : C::text, 400, 1);
                hit({seg.x - 4, seg.y - 4, seg.w + 8, seg.h + 30}, hitId, Cursor::Hand).down = [this, id = std::string(id)](const Mouse&) { setTheme(id); };
                sx += seg.w + 14;
            }
            break;
        }
        case R::Contrast: {
            const std::string key = prefKey(page, r.name), id = "pref:" + key;
            const bool on = prefBool(page, r.name, false);
            const Rect sw{x, y + 1, kSmall.switchWidth, kSmall.switchHeight};
            switchMark(id, sw, on, true);
            text(r.name, {sw.right() + 9, y, 300, 14}, 12, lit(id, C::textStrong, C::text));
            auto& h = hit({x - 4, y - 5, sw.w + 20 + measure(shownText(r.name), 12), 24}, id, Cursor::Hand);
            h.gives = true;
            h.tip = "Words, lines and marks stand further out of what is behind them";
            h.down = [this, key, on](const Mouse&) {
                m_prefs[key] = !on;
                rebuildColors();
            };
            break;
        }
        case R::Accent: {
            const std::string key = prefKey(page, r.name), now = prefString(page, r.name, accentChoices().front().label);
            std::vector<std::string> opts;
            for (const auto& c : accentChoices()) opts.push_back(c.label);
            label(r, true);
            const auto at = std::ranges::find(opts, now);
            choice("pref:" + key, opts, at == opts.end() ? 0 : int(at - opts.begin()), cx, [this, key, opts](int to) {
                if (to < 0 || to >= int(opts.size())) return;
                m_prefs[key] = opts[std::size_t(to)];
                applyAccent();
            });
            break;
        }
        case R::Renderer: {
            // Which path draws the picture. Automatic takes the graphics card when there is one; GPU insists on it; Software
            // only draws on the processor, the way out when the card is what goes wrong.
            const std::vector<std::string> opts{"Automatic", "GPU", "Software only"};
            const auto at = std::ranges::find(opts, prefString("Graphics", "Renderer", "Automatic"));
            label(r, true);
            choice("pref:Graphics/Renderer", opts, at == opts.end() ? 0 : int(at - opts.begin()), cx, [this, opts](int to) {
                if (to < 0 || to >= int(opts.size())) return;
                m_prefs["Graphics/Renderer"] = opts[std::size_t(to)];
                applyRenderBackend();
            });
            break;
        }
        case R::Reserved: {
            const std::string key = prefKey(page, r.name);
            label(r, true);
            (void)valueCell("pref:" + key, cx, y + 12, reservedRam(), "GB", 1, std::max(1.0, std::floor(installedRamGB() * 0.8)), 0.05, true, [this, key](double v) {
                m_prefs[key] = std::to_string(int(std::lround(v)));
            });
            break;
        }
        case R::Outputs: {
            // The monitors of this computer, and on which of them the picture alone is shown.
            text(shownText(r.name) + ":", {x, y + 2, 200, 14}, 12, C::text);
            const Rect table{x, y + 22, std::min(480.f, right - x), 160};
            m_c->fillRoundRect(table, 4, T(ControlInk::field));
            m_c->strokeRoundRect(table, 4, 1, T(ControlInk::border));
            const float middle = table.x + table.w * 0.72f;
            text("Device name", {table.x + 16, table.y + 9, 200, 14}, 12, C::textStrong, 600);
            text("Video stream", {middle - 70, table.y + 9, 140, 14}, 12, C::textStrong, 600, 1);
            float ry = table.y + 32;
            m_c->fillRect({table.x + 1, ry - 1, table.w - 2, 1}, T(ControlInk::border));
            const bool can = prefBool(page, kTransmit, true);
            for (const Host::Screen& s : m_host.screens()) {
                if (ry + 26 > table.bottom()) break;
                const std::string id = "pref:screen:" + s.id, key = prefKey(page, "Video stream " + s.id);
                ownText(s.name, {table.x + 10, ry + 6, middle - 80 - table.x, 14}, 12, s.ours || !can ? C::textMuted : C::text);
                bool on = !s.ours && sendsTo(s.id);
                checkBox(id, middle - 7, ry + 6, on, "", !s.ours && can, [this, key](bool to) { m_prefs[key] = to; });
                if (s.ours) {
                    hit({table.x, ry, table.w, 25}, id);
                    refuse(s.name, shownText("The program's own window is on this monitor."));
                }
                ry += 26;
                m_c->fillRect({table.x + 1, ry - 1, table.w - 2, 1}, T(ControlInk::border));
            }
            break;
        }
        case R::Installed: case R::Ram: {
            // The programs of the family share what the rest of the computer leaves: the one that is open in its colours,
            // the others faint beside it.
            const double total = installedRamGB(), reserved = reservedRam();
            const bool ours = r.kind == R::Ram;
            const std::string shown = gb(ours ? std::max(0.0, total - reserved) : total);
            if (!ours) {
                label(r, true);
                ownText(shown, {cx, y + 5, 90, 14}, 12, C::textStrong);
                break;
            }
            constexpr float kIcon = 18, kApart = 8;
            label(r, true);
            float at = cx;
            for (const auto& [mark, app, open] : kFamily) {
                const Rect box{at, y + 3, kIcon, kIcon};
                const std::string id = std::string("pref:app:") + mark, key = prefKey(page, std::string("With ") + app);
                const bool on = open || prefBool(page, std::string("With ") + app, false);
                const float lit = m_flow.to(id, on ? 1.f : hot(id) ? 0.65f : 0.35f);
                m_c->pushMoved({.about = box, .opacity = lit});
                icon(mark, box, C::textStrong);
                m_c->popMoved();
                if (on) m_c->fillRoundRect({box.x + 3, box.bottom() + 3, box.w - 6, 2}, 1, T(C::accent));
                auto& h = hit({box.x - 3, box.y - 3, box.w + 6, box.h + 9}, id, open ? Cursor::Arrow : Cursor::Hand);
                h.tip = app;
                if (!open) h.down = [this, key, on](const Mouse&) { m_prefs[key] = !on; };
                at += kIcon + kApart;
            }
            ownText(": " + shown, {at, y + 5, 90, 14}, 12, C::textStrong);
            if (const double own = ownRam(); own < total - reserved - 1e-6) ownText("FilmDraft Pro: " + gb(own), {at + 80, y + 5, 200, 14}, 12, C::textMuted);
            break;
        }
        }
        y += height(r);
    }
    m_c->popClip();
    clipHits(firstHit, room);
    if (most > 0) {  // a small window: what does not fit is scrolled to
        const float th = std::max(30.f, room.h * room.h / all), ty = room.y + (room.h - th) * scroll / most;
        m_c->fillRoundRect({room.right() - 7, ty, 4, th}, 2, T(C::controlRaised));
    }
}

}  // namespace fd
