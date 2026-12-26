#pragma once
// FotoDraft 2027 - the whole interface: what is drawn, what the pointer and keyboard do. It draws on a DraftUI Canvas
// and changes documents only through the engine's C API; the window, the file dialogs and the clipboard belong to the
// Host, so the same interface runs in a test without a window.
//
// Every frame is drawn from the state, and drawing registers what can be clicked (hit). There is no widget to keep in
// step with the document: after an edit the next frame simply shows it.
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <future>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <string_view>
#include <utility>
#include <vector>

#include "draftui/Opening.h"
#include "qassimz/draft_photo.h"
#include "draftui/Widgets.h"
#include "Spec.h"
#include "draftui/BoardColors.h"
#include "draftui/Canvas.h"
#include "draftui/Component.h"
#include "draftui/Controls.h"
#include "draftui/Flow.h"
#include "draftui/Layout.h"
#include "draftui/Menu.h"
#include "draftui/Theme.h"
#include "qassimz/draft.h"
#include "qd/core/Json.h"

namespace foto {

using draftui::Color;
using draftui::Rect;

enum class Cursor { Arrow, Hand, Grab, Cross, Move, SizeWE, SizeNS, SizeNWSE, SizeNESW, Text, None, No };

struct Mouse {
    float x = 0, y = 0;
    unsigned mods = 0;
    int button = 0;  // 0 left, 1 right, 2 middle
    bool twice = false;
    float pressure = 1;
    float tilt = 0, leaning = 0, turn = 0;  // of a pen: 0 upright .. 1 lying, which way it leans, round its own axis
};
struct Pixels {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
};

class Host {
public:
    virtual ~Host() = default;
    virtual void invalidate() = 0;
    virtual void setCursor(Cursor c) = 0;
    virtual void capture(bool on) = 0;
    virtual void setTitle(const std::string& title) = 0;
    virtual std::string openFile() = 0;                                                            // "" = cancelled
    virtual std::string openTable() { return {}; }  // a .cube file
    virtual std::string openBrushes() { return {}; }  // an .abr file
    virtual std::string openFolder() { return {}; }
    virtual std::array<int, 4> place() { return {}; }  // the window on the screen: x, y, w, h
    virtual void front() {}                            // the window before the others, and the keys go to it
    virtual std::string saveFile(const std::string& name, const std::string& extension) = 0;       // extension: "ftd"
    virtual int ask(const std::string& text, const std::vector<std::string>& answers) = 0;         // the answer's index, -1 = closed
    virtual void setClipboard(const Pixels& p) = 0;
    virtual std::optional<Pixels> clipboard() = 0;
    virtual void setWords(const std::string&) {}   // the clipboard, for text
    virtual std::string words() { return {}; }
    virtual void quit() = 0;
    virtual bool running(int) { return false; }  // whether the program with this number is alive
    virtual int number() { return 0; }           // this one's
    virtual void reveal(const std::string&) {}   // the folder a file is in, with the file chosen
    virtual void setFullScreen(bool) {}  // the window over the whole monitor, without its frame
};

enum class FormKind { Number, Check, Colour, Choice, Curve, Text, Words, Anchor };  // Text: only said; Words: typed

struct Paths {
    std::string fonts, icons, spec, logo;
    std::string mark, wordmark;  // FotoDraft's sign and EffectDraft's, as .svg
    std::string settings;  // the file the arrangement and the recent pictures are kept in; "" = not kept
    std::string tokens;    // DraftUI's md_tokens.json: every colour of every theme, and the distances
};

// Colours are DraftUI's by name (BoardColors, ControlInk) and go through the theme when they are drawn (Painter); what a
// control measures is in Component.h, how it moves in Motion.h. Here is only what no other program has.
using C = draftui::BoardColors;
struct S : draftui::Layout {
    static constexpr float top = 28, options = 36, homeBar = 64, strip = 38, dock = 320, status = 20, ruler = 18, head = 12, bars = 14;  // head: the arrows over the tools and the panels; bars: the picture's own scrollbars
    static constexpr float panelGutter = 2;  // the panels stand closer here than in a program that edits films
    static float tools(bool two = false) { return two ? control * 2 + 18 : control + 14; }
};

inline std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return s; }  // to look for words

// The opening screen in FotoDraft's colour; About shows it too.
opening::Look openingLook(const Paths& paths);

class Editor {
public:
    Editor(Host& host, Paths paths);
    ~Editor();
    bool load(std::string& error);
    std::string setting(const std::string& key) const;  // a preference as it is, or as it comes (Sheets.cpp)
    bool turnedOn(const std::string& key) const { return setting(key) == "1"; }

    void paint(draftui::Canvas& c, float w, float h);
    void mouseDown(const Mouse& m);
    void mouseMove(const Mouse& m, bool held);
    void mouseUp(const Mouse& m);
    void mouseLeave();
    void wheel(float x, float y, float turns, unsigned mods);
    bool key(int vk, unsigned mods);  // true: used
    void keyUp(int vk);
    void character(std::uint32_t c);
    void beat();  // sixty times a second, whatever the screen does: waits, the caret, the ants
    void tick(double ms = 16);  // about 60 times a second, with the time since the last
    void setTheme(const std::string& theme, const std::string& accent);  // "dark", "darkest", "light"; "blue", "amber"
    const std::string& theme() const { return m_theme; }
    Color shown(Color c) const { return m_painter.tone(c); }  // a colour by its name, as the theme draws it
    void setMotion(bool on) { m_motion = on; if (!on) land(); }  // off: everything is in its place at once
    bool canClose();

    bool newDocument(int w, int h, const std::string& background, const std::string& name);
    bool open(const std::string& path);
    // Files let go over the window, in design pixels: on a layer's row they go onto that layer, on the picture above the
    // active one where they fell, and anywhere else (or with nothing open) each opens in a tab of its own.
    void drop(const std::vector<std::string>& paths, float x, float y);
    void act(const std::string& ui, const qd::Json& args = qd::Json::object());  // what a "ui" row does
    bool run(const std::string& command, const qd::Json& args = qd::Json::object());
    void setTool(const std::string& id);
    // For tests and the pictures CI takes: steps as JSON, [["open", path], ["tool", "brush"], ["drag", x0, y0, x1, y1] ...]
    // in design pixels of the window. "" when every step worked.
    std::string script(const qd::Json& steps);
    void trace(bool on) { m_trace = on; }  // script() names each step on stderr before it runs
    const qd::Json& info() const { return m_info; }
    qd::Json brush() const { return brushNow(m_tool); }  // as it paints now
    std::string lastMessage() const { return m_toast; }
    bool offers(const std::string& id) const { return std::ranges::find(m_hits, id, &Hit::id) != m_hits.end(); }  // a control of this name is on the window
    Rect where(const std::string& id) const { const auto it = std::ranges::find(m_hits, id, &Hit::id); return it == m_hits.end() ? Rect{} : it->r; }
    float scrolled(const std::string& id) const { return id == "layers.scroll" ? m_layerScroll : id == "home:scroll" ? m_homeScroll : m_propScroll; }  // how far a list is scrolled
    const std::string& tool() const { return m_tool; }
    std::array<float, 2> onScreen(double x, double y) const { return toScreen(x, y); }  // a point of the picture, in the window
    double zoom() const { return m_docs.empty() ? 0 : m_docs[m_at].zoom; }
    std::array<double, 2> corner() const { return m_docs.empty() ? std::array<double, 2>{} : std::array<double, 2>{m_docs[m_at].x, m_docs[m_at].y}; }
    std::string arrangement() const;  // "color,swatches|properties*..." for tests: tabs, * the front one, () a closed group
    bool working() const { return m_plugin.busy; }  // a plug-in is, and everything else waits for it
    bool moving() const { return m_glide.has_value() || !m_drift.empty() || !m_leaving.empty() || m_formLeaving.has_value() || (m_about && m_motion) || m_again; }  // another picture is wanted at the next refresh of the screen

private:
    struct Group { std::vector<std::string> tabs; std::string front; bool open = true; float share = 0; bool icons = false; };  // share: 0 = as it comes; icons: stands beside the dock as its signs, and comes out over the picture
    struct Hit {
        Rect r;
        std::string id;
        Cursor cursor = Cursor::Arrow;
        std::string tip;
        std::function<void(const Mouse&)> down, drag, up;
        std::function<void(float)> wheel;
        std::function<void()> hover;  // when the pointer rests on it
    };
    struct Free { void operator()(qd_photo* p) const { qd_photo_free(p); } };
    struct Doc {
        std::unique_ptr<qd_photo, Free> photo;
        std::string name, path;
        double zoom = 1, x = 0, y = 0;  // screen design pixels, from the view's corner
        bool fitted = true;
        std::uint64_t key = 0;       // tells documents apart while they are saved beside the work
        int width = 0, height = 0;
        std::vector<std::uint8_t> pixels;  // beside another one: what its tile shows, and of which view
        std::array<double, 5> seen{};
        std::uint64_t parent = 0;    // of what a smart object holds: the picture it is in, and its layer there
        std::uint32_t parentLayer = 0;
        std::string kept;            // what the last recovery copy held: the history step and how many there were
    };
    struct Recent { std::string path, picture; std::int64_t when = 0; int width = 0, height = 0; };
    struct Lost { std::string file, name, path; std::int64_t when = 0; };  // work a program that ended left behind
    struct Job { std::future<std::pair<bool, std::string>> done; std::uint64_t doc = 0; int step = 0; std::string path, name; bool copy = false, silent = false; };
    struct Space { std::string name; std::vector<Group> groups; float dock = 0; std::optional<std::map<std::string, std::string>> keys; std::optional<std::vector<std::vector<std::string>>> bar; };
    struct Preset { std::string name; double width = 0, height = 0; std::string unit; double ppi = 72; };
    // A large dialog with pages: a new document, the preferences, the shortcuts, the tool strip, a workspace's name.
    struct Sheet {
        enum class Kind : std::uint8_t { New, Preferences, Keys, Tools, Workspace, Menus } kind{};
        std::string page, message;
        double born = 0;
        float scroll = 0;
        std::map<std::string, std::string> values;
        std::map<std::string, double> numbers;
        std::string chosen;       // Keys: the row that waits for its keys
        std::map<std::string, std::string> keys;
        std::vector<std::vector<std::string>> bar;
        std::vector<std::string> extra;
        std::string dragged;      // Tools: what is held, and where it would go
        std::array<int, 2> to{-1, -1};  // group, place; a place of -1 is a group of its own before that one; {-2} the extras
    };
    struct LayerRow {
        std::uint32_t id = 0, parent = 0;
        int index = 0, depth = 0, siblings = 0;
        const qd::Json* j = nullptr;
    };
    struct Field {  // the text being typed somewhere
        std::string id, text;
        std::size_t caret = 0;
        bool all = true, number = false;
        double step = 1;
        std::function<void(const std::string&, bool)> apply;  // text, finished
    };
    struct FormItem {
        FormKind kind = FormKind::Number;
        std::string key, label, unit;
        double min = 0, max = 100, value = 0;
        std::string text;
        std::vector<std::pair<std::string, std::string>> choices;  // value, label
        std::vector<std::array<float, 2>> points;
        bool fine = false;    // two places after the point
        std::string off = {};  // why it cannot be changed now
        std::string part = {}; // shown only while the item "part" says this; "-" for the one that has no name
    };
    struct Form {
        std::string title, ok = "OK";
        std::string filter = {};  // of a filter: which one, so that its places are shown on the picture
        std::vector<FormItem> items;
        std::function<void(Form&, const std::string&)> changed;  // after a value moved; the item's key
        std::function<bool(Form&)> done;                         // false keeps it open
        std::function<void()> cancelled;
        float x = -1, y = -1;  // moved by its title
        double born = -1e9;
        double number(const std::string& key) const;
        const FormItem* find(const std::string& key) const;
    };
    struct Popup {
        std::vector<Row> rows;
        float x = 0, y = 0;
        int hover = -1, bar = -1;  // bar: which menu of the bar
        std::vector<Row> all;      // when there are more than the window holds: rows is the part from `first` on
        std::size_t first = 0;
        std::function<void(const Row&)> pick;
        Rect r;
        std::vector<draftui::MenuItem> items;  // the rows as DraftUI draws them
        draftui::MenuLayout layout;
        std::vector<std::string> why;  // per row, what keeps it off
        double born = -1e9;
    };
    struct Style {  // the Layer Style dialog
        std::uint32_t id = 0;
        std::string chosen, before;  // the effect shown; the layer's effects when it opened
        qd::Json pending;            // per effect, what to change at the next tick
        qd::Json was = qd::Json::object();  // the layer's own blending when it opened
        int range = 0;               // Blend If: grey, red, green or blue
        float x = -1, y = -1;
        double born = 0;
    };
    struct Spot { double zoom = 1, x = 0, y = 0; };
    struct Compare {  // the document as it was opened, over the one it became
        std::unique_ptr<qd_photo, Free> was;
        std::uint64_t doc = 0;
        std::string how = "leftRight";  // leftRight | topBottom | single
        float at = 0.5f;                // where the line between them is
        std::vector<std::uint8_t> pixels;
        std::array<double, 5> drawn{};
    };
    struct Preview {  // the whole picture small, for the panels that watch it
        std::uint64_t serial = 0, doc = 0;
        int w = 0, h = 0;
        std::vector<std::uint8_t> pixels;
        std::array<std::array<std::uint32_t, 256>, 4> counts{};  // red, green, blue, and how light
    };
    struct Glide { Spot from, to; double born = 0; double ms = 0; };
    struct TabDrag { std::string id; float x = 0, y = 0; };
    struct Drop { int group = -1, index = -1; bool before = false; };
    struct Box {  // free transform
        double w = 0, h = 0, cx = 0, cy = 0, sx = 1, sy = 1, turn = 0, ox = 0, oy = 0;
        double kx = 0, ky = 0;                                                    // slanted, in radians
        std::array<std::array<double, 2>, 4> corner{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};  // of the box from 0 to 1, pulled one by one
        double rx = 0.5, ry = 0.5;                                                // what it turns about
        bool pivoted = false;
        int how = 0;                                                              // what is moved (qd_photo_transform_begin_as)
        std::string mode = "free";                                                // free | scale | rotate | skew | distort | perspective | warp
        std::string style = "none";                                               // of a warp; with "none" its mesh, when it has one
        double bend_ = 0, across_ = 0, down_ = 0;
        bool upright = false;
        std::vector<double> across, down, mesh;                                   // where it is split, and its points
        std::array<double, 6> matrix() const;
        qd::Json bend(bool mesh_) const;
        std::vector<std::array<double, 2>> at(const std::vector<std::array<double, 2>>& in, bool through) const;
        std::array<double, 2> back(double x, double y, bool through) const;
        std::array<double, 2> along(double dx, double dy) const;
        bool bent(bool through) const;
    };

    // ---- drawing helpers (Frame.cpp)
    void text(std::string_view s, const Rect& r, float size, Color c, int weight = 400, int align = 0, bool mono = false);
    float measure(std::string_view s, float size, int weight = 400, bool mono = false);
    void icon(std::string_view name, const Rect& r, Color c);
    Hit& hit(const Rect& r, std::string id, Cursor cursor = Cursor::Arrow);
    bool hot(const std::string& id) const { return m_hot == id; }
    void panel(const Rect& r);
    void iconButton(const std::string& id, std::string_view name, const Rect& r, const std::string& tip, std::function<void()> go, bool on = false, std::string_view off = {}, float size = 16);
    void button(const std::string& id, std::string_view label, const Rect& r, std::function<void()> go, bool primary = false, std::string_view iconName = {}, std::string_view off = {});
    void checkbox(const std::string& id, std::string_view label, float x, float y, float h, bool on, std::function<void()> go);
    void number(const std::string& id, std::string_view label, const Rect& r, double value, double min, double max, double step, std::string_view unit, std::function<void(double, bool)> set, int digits = 0);
    void slider(const std::string& id, const Rect& r, double value, double min, double max, std::function<void(double, bool)> set);
    void dropdown(const std::string& id, std::string_view label, const Rect& r, std::function<void()> open, std::string_view off = {});
    void textField(const std::string& id, const Rect& r, const std::string& value, std::function<void(const std::string&, bool)> apply, std::string_view hint = {}, bool mono = false);
    void editing(const Rect& inner, float size, bool mono, int align);
    void swatch(const Rect& r, const std::string& colour, float radius);
    void lit(const Rect& r, float radius, const std::string& id, bool can = true);  // the light under the pointer
    Color ink(const std::string& id, Color there, Color rest, bool can = true) { return draftui::blend(m_painter.tone(rest), m_painter.tone(there), can ? over(id) : 0.0f); }  // toned: drawn with Painter::plain
    draftui::Feel feel(const std::string& id, bool can = true) { return {can ? over(id) : 0.0f, can ? held(id) : 0.0f, can}; }
    void fieldBox(const std::string& id, const Rect& r, bool typing);
    void card(const Rect& r, const std::string& title);  // what a dialog stands on
    // A control goes back into the screen while it is held (motion::pressedScale).
    struct Pressed {
        Pressed(Editor& e, const std::string& id, const Rect& r);
        ~Pressed() { if (c) c->popMoved(); }
        Pressed(const Pressed&) = delete;
        Pressed& operator=(const Pressed&) = delete;
        draftui::Canvas* c = nullptr;
    };
    void scrollbar(const std::string& id, const Rect& area, float content, float& at);
    void scroll(float& at, float turns, float step);  // a wheel over a list: what `at` shows goes there, it does not jump

    // ---- the parts of the window
    void drawTop(const Rect& r);
    void drawOptions(const Rect& r);
    void drawTools(const Rect& r);
    void drawDocument(const Rect& r);
    void drawView(const Rect& r);
    void placeView(const Rect& r);  // where the picture is seen; what was fitted is fitted again
    void drawGrids();
    void drawOver();
    void drawTaskBar();
    void drawStatus(const Rect& r);
    void drawRulers(const Rect& r);
    void drawStart(const Rect& r);
    void drawPane(const Rect& r, bool alone);  // one document with its tabs, rulers and foot
    // ---- looking at it (Views.cpp)
    Color guideColour() const;
    void drawGuides();
    int guideAt(float x, float y) const;  // -1: none there
    void guideDown(int index, bool vertical, const Mouse& m);
    void guideDrag(const Mouse& m);
    void guideUp(const Mouse& m);
    void guideForm();
    void guideLayoutForm();
    double unitPixels(const std::string& unit, bool across) const;
    void lookForLines(bool selfToo);
    double snapped(double v, bool across, unsigned mods, std::initializer_list<double> with = {0.0});  // with: the edges that may land on a line, from v
    void compare(const std::string& how);  // "": on, or off again
    void drawCompare(const qd_photo_view& now);
    void drawCompareBar();
    void drawCompareChoice();
    std::size_t tilesOf(const std::string& how) const;
    void arrange(const std::string& how);
    std::vector<Rect> tileRects(const Rect& r);
    void drawQuiet(Doc& d, const Rect& r);
    void match(bool zoom, bool place);
    const Preview* preview();
    void drawNavigator(const Rect& r);
    void drawHistogram(const Rect& r);
    void drawInfo(const Rect& r);
    std::string readout(const std::string& what);
    void panelAct(const std::string& what);
    void panelMenu(const std::string& panel, float x, float y);
    static Spot fitted(const Rect& view, double w, double h, bool fill = false);
    // ---- the home screen and the large dialogs (Home.cpp, Sheets.cpp)
    bool atHome() const;
    void drawHome(const Rect& r);
    void drawRecent(const Rect& r);
    std::string homeFile(const std::string& name) const;  // a picture of the opening page, beside the program's sign
    void tryIt(std::string_view id);                      // one of the examples: a photograph with the work begun
    std::optional<Preset> sizeIn(const std::string& said) const;
    void lookForRecent();     // which of them are still there
    void keepPicture(Recent& r);
    std::string folder(const char* name) const;  // beside the settings; "" when nothing is kept
    void openSheet(Sheet s);
    void closeSheet(bool ok);
    void drawSheet();
    void drawNewSheet(const Rect& r);
    void drawPreferences(const Rect& r);
    void drawKeysSheet(const Rect& r);
    void drawToolsSheet(const Rect& r);
    void drawSpaceSheet(const Rect& r);
    void newSheet();
    void takePreset(const Preset& p);
    bool sheetKey(int vk, unsigned mods);
    void nav(const std::string& id, std::string_view label, std::string_view iconName, const Rect& r, bool on, std::function<void()> go, std::string_view off = {});
    void dashed(const Rect& r, Color c);  // a frame that something can be put in
    void sheetTitle(const Rect& r, const std::string& title);
    // ---- what the person set (Sheets.cpp)
    double settingNumber(const std::string& key) const;
    void set(const std::string& key, const std::string& value);
    void customise();         // the menus' keys and the tool strip as the person made them
    void saveSpace(const std::string& name, bool keys, bool bar);
    // ---- saving beside the work (Jobs.cpp)
    bool write(const std::string& path, bool copy, bool silent = false);
    void finishJobs(bool wait);
    void keepSafe();          // recovery copies of what was not saved
    void forgetSafe(std::uint64_t doc);
    void lookForLost();
    void drawStrip(const Rect& r);
    void drawFlyout();
    void drawPanel(const std::string& id, const Rect& r);
    void columns(const Rect& r, bool wide, const std::string& id, const std::string& tip, std::function<void()> go);  // two small arrows: more or less
    void drawSearch(const Rect& r);
    std::function<void(const Mouse&)> searchIn(const Rect& b);  // what a press on the search does: the words are looked for, the menu under `b`
    void drawBars(const Rect& all, const Rect& status);  // how far the picture goes past its window
    void drawDock(const Rect& r);
    Rect tabHeader(const Rect& r, std::size_t group);
    void drawTabDrag();
    void dropTab();
    std::vector<float> groupHeights(float room) const;
    void keepHeights();  // from here on the sizes are the ones on screen
    void workspace(const std::string& name);
    Group* groupOf(std::string_view panel);
    bool shown(std::string_view panel) const;
    void show(const std::string& panel, bool orHide = false);
    void remind();  // the arrangement changed: keep() soon
    void recall();
    static std::vector<Group> groupsFrom(const qd::Json& dock);
    static qd::Json groupsJson(const std::vector<Group>& list, float width);
    void keep();
    void drawColour(const Rect& r);
    void drawSwatches(const Rect& r);
    void drawProperties(const Rect& r);
    void drawDocumentProperties(const Rect& r);
    void drawAdjustments(const Rect& r);
    void drawHistory(const Rect& r);
    void drawLayers(const Rect& r);
    void curveBox(const std::string& id, const Rect& r, const std::vector<std::array<float, 2>>& points, std::function<void(std::vector<std::array<float, 2>>, bool)> set);
    void drawForm();
    void drawPopups();
    void drawPopup(std::size_t at);
    void drawTip();
    void drawAbout();
    void drawStyle();
    void drawBlending(const Rect& r, const qd::Json& layer);
    void drawToast();

    // ---- motion (Motion.cpp)
    float since(double born, float ms);  // 0..1, slowing down; asks for the next frame until it is there
    // How far in what stands in a place is, since it is something else than before: 0 when it has just come.
    float fresh(const std::string& place, const std::string& what, float ms = draftui::motion::hoverMs);
    float flow(const std::string& key, float target, float ms = draftui::motion::hoverMs) { return m_motion ? m_flow.to(key, target, ms) : target; }
    Rect flow(const std::string& key, const Rect& target) { return m_motion ? m_flow.to(key, target) : target; }  // from place to place
    float over(const std::string& id) { return flow(id + "/over", hot(id) ? 1.0f : 0.0f); }
    float held(const std::string& id) { return flow(id + "/held", m_held && m_held->id == id ? 1.0f : 0.0f); }
    void ghost(double left, float ms, const std::function<void()>& draw);  // drawn once more while it fades
    Spot goal() const;
    void goTo(const Spot& to, float ms);
    void glide();
    void land();
    void settle();

    // ---- what happens
    Doc* doc() { return m_docs.empty() ? nullptr : &m_docs[m_at]; }
    qd_photo* photo() { return m_docs.empty() ? nullptr : m_docs[m_at].photo.get(); }
    void addDoc(qd_photo* p, std::string name, std::string path);
    void refresh();  // reads the document again after a change
    // While drawing, a wish to draw again waits for the next tick: asked for at once it would keep Windows painting and
    // never let a timer or the pointer in.
    void redraw() { if (m_painting) m_again = true; else m_host.invalidate(); }
    void say(std::string message);
    bool fails();  // says why the last engine call did not work
    std::string whyNot(const Row& r) const;
    void choose(const Row& r);
    void openMenu(std::vector<Row> rows, float x, float y, std::function<void(const Row&)> pick = {}, int bar = -1);
    void closeMenus();
    bool save(bool as, bool copy);
    bool place(const std::string& path, std::uint32_t onto, std::optional<std::array<double, 2>> middle = {});
    bool closeDoc(std::size_t i);
    void revertDoc();
    void exportLayer();
    enum class Paste { InPlace, Into, Outside };
    void pasteAs(Paste how);
    void setScreen(int mode);
    std::size_t layersChosen() const { return m_info.contains("selected") ? m_info.at("selected").size() : 0; }
    void fit(bool smooth = false);
    void zoomTo(double z, float sx, float sy, bool smooth = true);
    void remember(const std::string& path);
    const qd::Json* activeLayer() const;
    void setLayer(const char* key, qd::Json value, bool live = false);
    void setColour(const std::string& hex, bool back = false);
    void fontMenu(float x, float y, std::function<void(const std::string&)> pick);
    void setHsb(double h, double s, double b);
    void finishField(bool keep);
    void openForm(Form f);
    void closeForm(bool ok);
    void adjustForm(const std::string& type);
    void sharpenForm();
    void filterForm(const std::string& type);  // from the engine's own description of it
    void previewCommand(const std::string& command, const std::function<qd::Json(const Form&)>& args, Form f);
    void fillForm();
    void strokeForm();
    void trimForm();
    void turnForm();
    void fitForm();
    void defringeForm();
    void imageForm();
    void canvasForm();
    void drawMenusSheet(const Rect& r);
    std::optional<Color> tintOf(const std::string& name) const;  // a menu row's colour
    void drawCropGuide(const Rect& r);
    void cropMenu(float x, float y);
    void straighten(double degrees);
    void selectionForm(const std::string& how);
    void openStyle(std::string effect);
    void closeStyle(bool ok);
    void styleSet(const std::string& key, qd::Json value);
    void sendStyle();
    const qd::Json* layerById(std::uint32_t id) const;
    qd::Json effectNow(const std::string& id) const;
    static std::vector<Row> blendRows(const std::string& now, bool group);
    static std::string blendName(const std::string& key);

    // ---- tools (Tools.cpp)
    std::array<double, 2> toDoc(float x, float y) const;
    std::array<float, 2> toScreen(double x, double y) const;
    std::string toolNow(unsigned mods) const;  // the tool, or the one a held key lends
    void viewDown(const Mouse& m);
    void viewDrag(const Mouse& m);
    void viewUp(const Mouse& m);
    void finishTool(bool keep);  // closes a crop, transform or text being made
    // ---- the transform box (Transform.cpp)
    void beginTransform(const std::string& mode = "free", int how = 0);
    void endTransform(bool keep);
    bool boxDown(const Mouse& m, double x, double y);
    void boxDrag(const Mouse& m, double x, double y);
    bool boxKey(int vk);
    void boxMenu(float x, float y);
    void turnBox(double degrees, bool across, bool down);
    void drawBox();
    void drawBoxFrame();
    std::vector<std::array<double, 2>> warpPoints() const;
    void warpMesh(const qd::Json& how);
    void warpStyle(const std::string& style);
    bool warpHolds(std::size_t n) const;
    int warpAt(float x, float y) const;  // 100 on: a point; 50, 51: how much a style bends; 60: the picture; 9: beside it
    std::vector<std::size_t> m_boxPoints;  // of the mesh, that are chosen
    std::string m_split;                   // upright | level | both: the next press splits the mesh there
    bool m_pivot = false;                  // the place it turns about is shown
    bool m_boxLinked = true;               // width and height go together
    // ---- pins and planes on the picture (Puppet.cpp)
    struct Warping {
        struct Pin { std::array<double, 2> from{}, to{}; bool fixed = false; double turn = 0; int depth = 0; };
        struct Plane { std::array<std::array<double, 2>, 4> from{}, to{}; };
        struct Side { std::size_t plane = 0, side = 0; bool level = false; };
        bool planes = false, dirty = false, hidden = false;
        std::string mode = "normal";
        int density = 1;
        double expansion = 2;
        bool mesh = true;
        std::vector<Pin> pins, before;
        std::vector<std::size_t> chosen;
        qd::Json net;                       // as it lies now (qd_photo_net)
        bool laid = false, wasLaid = false;  // the planes are laid down, and it is now they that are pulled
        std::vector<Plane> plane, planesBefore;
        std::vector<Side> straight;         // sides that stay level or upright
        std::pair<std::size_t, std::size_t> taken{99, 0};  // a plane, and its corner or side
        std::size_t at = 0;
        qd::Json args() const;
    };
    void openWarping(bool planes);
    bool warpingRuns() const;
    void warpingBeat();
    void closeWarping(bool keep);
    int pinAt(float x, float y) const;
    bool throughNet(double x, double y, std::array<double, 2>& was) const;
    double turnAt(const Warping::Pin& p) const;
    bool warpingDown(const Mouse& m, double x, double y);
    void warpingDrag(const Mouse& m, double x, double y);
    void warpingDo(const std::string& what);
    void pinMenu(float x, float y, int pin);
    void moveCorner(std::array<double, 2> from, std::array<double, 2> to, bool laid);
    bool planeDown(const Mouse& m, double x, double y);
    void planeDrag(const Mouse& m, double x, double y);
    void planeUp(int took);
    void straightSides();
    void straightenPlanes(bool level, bool upright);
    void layPlanes(bool laid);
    bool warpingKey(int vk, unsigned mods);
    void drawWarping();
    std::optional<Warping> m_warping;

    std::optional<Box> controlsBox() const;  // round the layer, while Show Transform Controls is on
    void resetTool(bool all);
    void fitCrop();                          // the crop's frame in the proportion that was chosen
    double cropRatio() const;                // width over height; 0: any
    void sendTransform();
    Cursor viewCursor(const Mouse& m) const;
    int handleAt(float x, float y) const;  // 0..7 round the box from the top left, 8 inside, 9 near outside, -1 away
    std::array<std::array<float, 2>, 4> boxOnScreen() const;
    void pick(double x, double y, bool back);
    // ---- type (Type.cpp)
    static bool types(std::string_view tool) { return tool == "type" || tool == "verticalType"; }
    static qd::Json startType();
    const qd::Json* typeLayer() const;               // the text that is written, or the active layer when it is one
    qd::Json typeNow() const;                        // the look a change would reach, paragraph included
    void typeSet(qd::Json change, bool live);        // for what is chosen, else all of the layer; and for what is written next
    std::pair<std::size_t, std::size_t> chosen() const;
    void keepWriting();
    void typeIn(const std::string& s, std::size_t from, std::size_t to);
    void typeBegin(std::uint32_t id, std::size_t caret, std::size_t anchor);
    const qd::Json& typePlaces();
    std::size_t lineOf(std::size_t caret);
    std::array<double, 4> caretAt(std::size_t caret);
    std::size_t nearestIn(std::size_t line, double x, double y);
    std::size_t typeAt(double x, double y);
    void caretTo(std::size_t to, bool choose);
    std::pair<std::size_t, std::size_t> wordAt(std::size_t i) const;
    bool typeKey(int vk, unsigned mods);
    std::array<std::array<double, 2>, 4> typeFrame();
    int typePart(float sx, float sy);
    bool typeDown(const Mouse& m, double x, double y);
    void typeDrag(const Mouse& m, double x, double y);
    void drawTyping();
    const qd::Json& stylesOf(const std::string& family);
    void typeFamily(const std::string& id, const Rect& r);
    void typeStyle(const std::string& id, const Rect& r);
    void dial(const std::string& id, std::string_view sign, const std::string& tip, const Rect& r, double value, double lo, double hi, double step, std::string_view unit, std::function<void(double, bool)> set, int digits = 0);
    float typeLetters(const std::string& id, float x, float y, float w);    // where it ended
    std::string_view typeSide();                                            // "left" or "right"
    float typeParagraph(const std::string& id, float x, float y, float w);
    static bool featureOn(const qd::Json& now, std::string_view tag, bool own);
    bool fontHas(const qd::Json& now, std::string_view tag);
    void typeColour(const std::string& now);
    void drawCharacter(const Rect& r);
    void drawParagraph(const Rect& r);
    void drawGlyphs(const Rect& r);
    void glyphCell(const std::string& id, const Rect& r, const qd::Json& now, unsigned glyph, char32_t letter, const std::string& name, const std::string& feature);
    void putGlyph(unsigned glyph, char32_t letter, const std::string& feature);
    void recallTypeStyles();
    void keepTypeStyles();
    void drawTypeStyles(const Rect& r, bool paragraphs);
    void warpForm();
    bool typeAct(const std::string& ui, const qd::Json& args);
    bool typeChecked(const Row& k) const;
    // ---- the places of a filter on the picture (Pins.cpp)
    static bool hasPins(const Form& f);
    void drawPins();
    void pinned(const std::string& key, double value);
    // ---- smart objects (Smart.cpp)
    static bool staysFilter(std::string_view command);
    qd::Json asSmart(const std::string& command, qd::Json args) const;
    void leaveSmart();
    struct SmartDone { Editor& e; ~SmartDone() { e.leaveSmart(); } };  // however a window of a filter closes
    void openSmartFilter(int at);
    void takeSmart(Form& f) const;
    void smartBlending(int at);
    bool smartAct(const std::string& ui);
    bool saveInside();
    float smartLines(const qd::Json& layer) const;
    void drawSmartLines(const qd::Json& layer, std::uint32_t id, float left, float top, float right);
    int m_smartAt = -1, m_smartDrag = -1;  // the filter that is open again; the one that is dragged
    qd::Json m_smartArgs;
    // ---- the Filter Gallery (Gallery.cpp)
    struct GalleryWork {
        std::array<int, 4> area{};
        std::vector<qd::Json> types, effects;     // the filters there are; those that are on it, the first undermost
        std::size_t chosen = 0;
        std::string folder = "Artistic", key;
        double seed = 1, zoom = 1, panX = 0, panY = 0, born = 0;  // zoom 0: all of it
        std::array<double, 2> panFrom{};
        float pressX = 0, pressY = 0, shelf = 0;  // how far the shelf is scrolled
        bool shelved = false, slow = false;
        std::map<std::string, Pixels> thumbs;
        Rect view{}, at{};                        // at: the pixels of the page in `shot`
        Pixels shot;
    };
    void openGallery();
    void closeGallery(bool keep);
    qd::Json galleryArgs() const;
    const qd::Json* galleryType(const std::string& id) const;
    void galleryPick(const std::string& id);
    double galleryFit() const;
    double galleryScale() const;
    std::array<double, 2> galleryCorner() const;
    void galleryZoom(double to, float x, float y);
    bool galleryKey(int vk, unsigned mods);
    void galleryView(const Rect& r);
    void galleryShelf(const Rect& r);
    void galleryValues(const Rect& r);
    void drawGallery();
    std::optional<GalleryWork> m_gallery;
    qd::Json m_galleryLast;
    // ---- the Liquify window (Liquify.cpp)
    struct LiquidGone { void operator()(qd_photo_liquid* p) const; };
    struct LiquidWork {
        std::unique_ptr<qd_photo_liquid, LiquidGone> net;
        std::array<int, 4> area{};
        double born = 0, size = 0, density = 50, pressure = 100, rate = 80, zoom = 0, panX = 0, panY = 0;  // zoom 0: all of it
        std::string tool = "warp", pull, key;    // what the pointer does now; what the picture was made for
        std::array<double, 2> panFrom{};
        float pressX = 0, pressY = 0, scroll = 0;
        bool stays = false, pin = true, image = true, mesh = false, ice = true, whole = true, slow = false;
        std::size_t meshSize = 1, iceColour = 0;
        int stamp = 0, knew = -1;                // goes up with every change of the net; when `some` was asked
        bool some = false;                       // there is something done to it
        Rect view{};
        Pixels shot;
    };
    void openLiquify();
    void closeLiquify(bool keep);
    double liquidScale() const;
    std::array<double, 2> liquidCorner() const;
    void liquidZoom(double to, float x, float y);
    std::array<double, 2> liquidAt(float x, float y) const;
    void liquidAll(const char* tool, double amount);
    void liquidDown(const Mouse& m);
    void liquidDrag(const Mouse& m);
    void liquidBeat(double ms);
    bool liquidKey(int vk, unsigned mods);
    void liquidMesh(bool save);
    void liquidView(const Rect& r);
    void drawLiquify();
    std::optional<LiquidWork> m_liquid, m_liquidLast;
    qd::Json m_liquidMesh;
    // ---- the Raw window (Raw.cpp, RawMore.cpp)
    struct RawGone { void operator()(qd_photo_raw* p) const; };
    struct RawShot { std::string key, marked; Pixels px; std::vector<std::uint8_t> flags; int stamp = 0; };  // a picture that was made, and what for
    struct RawWork {
        std::unique_ptr<qd_photo_raw, RawGone> from;
        std::array<int, 4> area{};
        double born = 0;
        qd::Json now;                            // the settings
        std::vector<qd::Json> before, after;     // to go back to, and forth
        bool held = false, slow = false;         // a control is held; the picture takes long to make
        std::string page = "edit", tool, curve = "parts", mixTab = "mixer", mix = "hue", wheel = "three", upright = "off";
        std::vector<std::string> open{"light", "color"};
        bool byHue = false, whole = true, darkClip = false, lightClip = false, grid = false, overlay = true, erase = false;
        std::size_t hue = 0;
        int spot = 0, mask = -1, compare = 0;    // compare: 0 after, 1 a line between, 2 side by side, 3 before
        float split = 0.5f, brushFeather = 0.5f, brushFlow = 1;
        double brush = 160, zoom = 0, panX = 0, panY = 0;  // zoom 0: all of it
        std::map<std::string, float> scroll;
        Rect view{};
        RawShot shot, was;
        std::array<std::uint32_t, 768> counts{};
        std::string counted;                     // the settings that the counts of the whole were made for
        std::string pull;                        // what the pointer moves on the picture
        std::array<double, 2> panFrom{};
        float pressX = 0, pressY = 0;
        double pullFrom = 0, pullX = 0, pullY = 0;
        qd::Json start;
        int part = -1, fix = -1, tries = 0;      // the part of the mask, the mended place that is chosen
        std::string fixKind = "remove";
        double fixSize = 40, fixFeather = 0.3, fixOpacity = 1, eyeSize = 40, dustFaint = 50, presetAmount = 1;
        std::vector<double> line;                // a place while it is painted
        bool dust = false;
        int only = 0;                            // while Alt is held on a slider: 1 what is pure white, 2 pure black, 3 what is sharpened
        std::string path;                        // of a camera's file; empty: a layer is developed
        qd::Json camera, kelvinRow, tintRow;     // what the file says, and the two controls of the light
        qd::Json presetFrom, presetTo;           // the settings before the last preset, and with it
        std::map<std::string, RawShot> tiles;    // the picture in every profile
        std::vector<std::string> shut;
    };
    void openRaw();
    std::vector<double> rawWhere(const char* way, const std::vector<double>& points) const;
    qd::Json* rawFix();
    bool rawFixDown(const Mouse& m);
    void rawFixDrag(const Mouse& m);
    void rawFixUp();
    void rawFindPlace(qd::Json& now);
    void rawFixDraw();
    float rawFixes(float x, float y, float w);
    void rawFixGone();
    float rawProfiles(float x, float y, float w);
    float rawTables(float x, float y, float w);
    void rawStrength(double amount, bool live);
    void rawPresetsOut();
    void rawPresetsIn();
    float rawVersions(float x, float y, float w);
    void rawGuided();
    void rawGuideDraw();
    void openCamera(const std::string& path);
    void placeCamera(bool wait);
    float rawLightOf(float x, float y, float w);  // the light a camera's file was taken in
    void keepBeside();
    std::uint64_t rawKeyOf() { return m_raw && !m_raw->path.empty() ? std::hash<std::string>{}(m_raw->path) | 1ull << 63 : doc() ? doc()->key : 0; }
    qd::Json* rawShape();  // of the mask that is chosen, or of its part
    void closeRaw(bool keep);
    void recallRaw();
    void keepRaw();
    const qd::Json& rawEntry(std::string_view id, bool mask) const;
    qd::Json* rawMask();
    double rawNumber(const std::string& id, bool mask = false);
    void rawChange(const std::function<void(qd::Json&)>& change, bool live);
    void rawSet(const std::string& id, double v, bool live, bool mask = false);
    void rawTake(const qd::Json& settings, bool over);
    bool rawKey(int vk, unsigned mods);
    double rawScale() const;
    void rawZoom(double to, float x, float y);
    std::array<double, 2> rawCorner() const;
    std::array<double, 2> rawAt(float x, float y) const;
    std::array<float, 2> rawTo(double x, double y) const;
    void rawPicture(RawShot& shot, const qd::Json& settings, const Rect& r, double fromX, double fromY, bool counts, int show);
    void rawView(const Rect& r);
    void dotted(const Rect& r);
    Cursor rawCursor() const;
    void rawDown(const Mouse& m);
    void rawDrag(const Mouse& m);
    void rawUp(const Mouse& m);
    void rawHandles();
    float rawRow(const qd::Json& value, float x, float y, float w, bool mask = false, const std::string& label = {});  // where it ended
    float rawGroup(std::string_view panel, std::string_view group, float x, float y, float w);
    void rawWheel(const std::string& id, const Rect& r);
    void rawTabs(const std::string& id, const std::vector<std::pair<std::string, std::string>>& tabs, const std::string& now, const Rect& r, std::function<void(const std::string&)> pick);
    void rawHistogram(const Rect& r);
    float rawPanel(std::string_view id, float x, float y, float w);
    void rawMaskAct(const std::string& what);
    float rawMasks(float x, float y, float w);
    float rawPresets(float x, float y, float w);
    void drawRaw();
    // ---- plug-ins made for Photoshop (Plugins.cpp)
    struct PluginGone { void operator()(qd_photo_plugin* p) const; };
    struct PluginWork {
        std::unique_ptr<qd_photo_plugin, PluginGone> run;  // stays after it is done: the same filter can be done again
        std::string which;
        qd::Json what;
        std::uint64_t doc = 0;
        double born = 0;
        int percent = 0;
        bool busy = false, stopping = false;
    };
    void lookForPlugins(bool wait = false);
    void placePlugins(bool wait = false);
    void runPlugin(const qd::Json& plugin, bool silent);
    void watchPlugin();
    void stopPlugin();
    void drawPlugin();
    float drawPluginPage(float x, float y, float w);
    // ---- brushes (Brushes.cpp)
    static bool brushes(std::string_view tool);     // the tools that paint with the chosen brush
    qd::Json brushNow(std::string_view tool) const;  // the brush as it paints now, for the engine
    void brushSet(const std::string& key, qd::Json value);  // "sizes.jitter" is one inside another
    const qd::Json& brushAt(const std::string& key) const;
    void takeBrush(std::size_t i);
    void recallBrushes();
    void keepBrushes();
    bool importBrushes(const std::string& path);
    void nameBrush(const std::string& title, const std::string& now, std::function<void(const std::string&)> done);
    void brushAct(const std::string& what);
    void brushPicture(const qd::Json& brush, bool mark, const Rect& r);
    void brushList(const Rect& r, const std::string& id, float& at);
    void brushSize(const Rect& r, const std::string& id);
    void drawBrushes(const Rect& r);
    void angleBox(const std::string& id, const Rect& r, double angle, double round, std::function<void(double, double, bool)> set);
    void drawBrushSettings(const Rect& r);
    void openPicker(float x, float y);
    void drawPicker();
    void foldMenu(float x, float y);
    void smoothMenu(float x, float y);
    void drawFolds();
    bool drawTip(float mx, float my);

    Host& m_host;
    Paths m_paths;
    Spec m_spec;
    draftui::Painter m_painter;
    draftui::Widgets m_widgets{m_painter, m_paths.icons};
    draftui::Painter* m_c = nullptr;  // m_painter, once there is a canvas
    float m_w = 0, m_h = 0;
    bool m_painting = false, m_again = false, m_trace = false;
    bool m_motion = true, m_ghost = false;
    double m_clock = 0;  // milliseconds, moved on by tick()
    draftui::Flow m_flow;
    std::unordered_map<std::string, std::pair<std::string, double>> m_shown;  // what stands in a place, and since when
    std::string m_flyout;                       // the panel that came out of the strip of signs, "" for none
    Rect m_flyRect{};
    std::optional<std::array<float, 2>> m_barAt;  // where the task bar was put, from where it comes
    float m_dockTall = 0, m_dockWide = 0;       // as they were drawn last: panels slide among themselves, not with the window
    std::unordered_map<float*, float> m_drift;  // lists on their way to where the wheel sent them
    double m_beat = 0;                          // towards the next sixtieth of a second
    std::optional<draftui::ThemeTokens> m_tokens;
    std::string m_theme = "dark", m_accent = "blue";  // the approved design: the tokens' dark theme and its own accent
    std::optional<Glide> m_glide;
    std::vector<Popup> m_leaving;
    std::optional<Form> m_formLeaving;
    std::string m_toastLeaving;
    double m_menusLeft = 0, m_formLeft = 0, m_toastBorn = -1e9, m_toastGone = 0, m_tipBorn = -1e9, m_tipSeen = -1e9;
    std::vector<Hit> m_hits, m_nextHits;
    std::string m_hot, m_tipFor;
    int m_tipWait = 0;
    std::optional<Hit> m_held;
    bool m_twice = false;  // the press that is held was a double click
    Mouse m_mouse;
    bool m_inside = false;

    std::vector<Doc> m_docs;
    std::size_t m_at = 0;
    int m_untitled = 0;
    qd::Json m_info;
    std::vector<LayerRow> m_rows;
    std::uint64_t m_serial = 0;
    struct BrushRow { std::string name, group; qd::Json brush; };
    struct Thumb { std::uint64_t serial = 0; Pixels px; };
    std::map<std::pair<std::uint32_t, bool>, Thumb> m_thumbs;
    std::map<std::uint32_t, Thumb> m_smartThumbs;  // of the masks of smart filters
    std::vector<Recent> m_recent;
    std::vector<Lost> m_lost;
    std::map<std::string, bool> m_missing;  // recent files that are not there any more
    bool m_home = false, m_homeList = false, m_homeTips = true;  // over open documents; a list and not pictures; the row of sizes
    bool m_layerByName = false, m_docKeep = false;  // the layers are looked for by name; the canvas keeps its shape
    std::string m_layerFind, m_homeSize;  // the size said on the opening page
    std::vector<std::string> m_folded;  // headings of Properties that are closed
    std::string m_homeFind, m_homeSort = "last", m_homePage = "home";  // home, files
    bool m_homeTurned = false;  // the last first
    float m_homeScroll = 0, m_homeEnd = 0;  // where its last row ended
    std::optional<Sheet> m_sheet, m_sheetLeaving;
    double m_sheetLeft = 0;
    std::map<std::string, std::string> m_menus;  // rows of the menus that are hidden ("-") or have a colour (its name)
    bool m_allRows = false;                      // every row is shown until the menu closes
    std::map<std::string, std::string> m_settings, m_keys;  // what differs from how it comes
    std::vector<std::vector<std::string>> m_bar;            // the strip's groups; empty: as it comes, an empty group: a divider
    std::vector<Space> m_spaces;
    std::vector<Preset> m_presets, m_lastSizes;
    Spec m_asItComes;
    std::vector<Job> m_jobs;
    std::uint64_t m_nextDoc = 0;
    double m_safeAt = 0;
    std::map<int, double> m_lent;  // a tool's letter that is held: since when
    std::string m_lentFrom;
    std::optional<Rect> m_hovered;  // the tool whose group a resting pointer opened
    std::string m_lastFilter;
    qd::Json m_lastFilterArgs;

    std::optional<Compare> m_compare;
    Preview m_preview;
    std::string m_histogram = "colours";
    std::string m_tiling;                // how the documents lie beside each other; "": in tabs
    std::vector<std::uint64_t> m_tiles;  // which, by their keys
    std::uint64_t m_tileWas = 0;
    std::vector<double> m_linesX, m_linesY;    // to snap to, while something is in the hand
    std::optional<double> m_alongX, m_alongY;  // the ones it is on
    std::array<double, 2> m_rulerStep{};       // from one mark of a ruler to the next, in pixels of the picture
    bool m_guidesOn = true;
    int m_shot = -1;                           // the snapshot that was gone to last; -1: a step of the history
    double m_took = 0, m_layerBytes = 0;       // the last command, in milliseconds
    std::uint64_t m_layerBytesAt = ~0ull;
    int m_layerCount = 0;
    Rect m_view;                    // where the picture is on screen
    std::vector<std::uint8_t> m_pixels;
    std::array<double, 7> m_drawn{};  // what m_pixels shows: drawn again only when the picture or the view changed
    const qd_photo* m_drawnOf = nullptr;  // only compared; a new document never says it was drawn
    bool m_stale = true;
    int m_ants = 0, m_ticks = 0;
    bool m_extras = true, m_rulers = false, m_panels = true, m_dockOn = true, m_optionsOn = true, m_toolsOn = true, m_barOn = true;
    bool m_edges = false, m_antsOn = true, m_grid = false, m_pixelGrid = true;
    int m_screen = 0;  // 0: a window, 1: the whole monitor, 2: the picture alone on it
    std::string m_workspace = "Essentials";
    std::optional<std::pair<std::string, qd::Json>> m_turned;  // the last transform, as the command that does it again
    std::optional<std::array<double, 2>> m_toggled;  // the step Toggle Last State went to, and which way it goes next
    std::array<int, 4> m_copied{};  // where what this program copied last came from
    std::vector<Group> m_groups;
    std::vector<float> m_groupH;
    float m_dockW = S::dock;
    std::optional<TabDrag> m_tabDrag;
    Drop m_drop;
    Rect m_dropMark;
    int m_keepIn = 0;
    std::string m_layerKind = "all";  // which kinds the list shows
    std::map<std::string, std::string> m_adjustPart;  // which range or channel of an adjustment the panel shows
    float m_layerScroll = 0, m_propScroll = 0, m_historyScroll = 0;

    qd::Json m_brush;                    // the brush in the hand, but for its size, hardness, opacity and flow (m_opt)
    std::vector<BrushRow> m_brushes;
    int m_brushAt = -1, m_brushMade = 0;
    std::string m_brushFind, m_brushPage, m_outlineOf;
    std::vector<std::string> m_brushFolded;
    float m_brushScroll = 0, m_pickScroll = 0, m_brushPageScroll = 0, m_tipScroll = 0;
    std::map<std::string, Pixels> m_brushPictures;  // one byte a pixel: how much it covers
    Pixels m_outline;
    std::optional<Rect> m_picker;

    std::string m_tool = "move";
    std::map<int, std::string> m_groupTool;  // the tool each group shows
    bool m_space = false;
    std::string m_front = "#E06400", m_back = "#FFFFFF";
    std::array<double, 3> m_hsb{27, 1, 0.88};
    struct {
        float size = 60, hardness = 80, opacity = 100, flow = 100, strength = 50;
        bool pressure = true;
        float feather = 0, tolerance = 32, radius = 0, strokeWidth = 0;
        bool antialias = true, contiguous = true, allLayers = true, scrubby = true, autoSelect = true, radial = false, filled = true, deleteCropped = false;
        bool groups = false, controls = false;   // Move: whole groups; the box round the layer before it is asked for
        std::string style = "normal", ratio = "free";  // Marquee: normal | ratio | size; Crop: free | original | "4:5"
        float across = 1, down = 1;
        float cropW = 1080, cropH = 1080, cropPpi = 72;  // Crop to a size
        std::string cropFill = "clear";                  // what the page gets where it grows: clear | back
        bool aligned = true, patchThere = false, toHistory = false;  // Clone Stamp; Patch: what is selected mends the place it is taken to; Eraser
        float pupil = 50, darken = 50;                                // Red Eye
        std::string pattern = "effectdraft-paper";                    // Pattern Stamp
        std::string eraser = "brush";  // brush | pencil | block
        std::string mode = "new";
    } m_opt;
    decltype(m_opt) m_optAsItComes;

    struct {
        std::string tool;
        bool on = false, moved = false;
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        float sx = 0, sy = 0;
        double viewX = 0, viewY = 0;
        std::string mode;
        std::vector<std::array<double, 2>> points;
        int handle = -1;
        Box box;
        std::array<double, 4> rect{};
    } m_drag;
    std::vector<std::array<double, 2>> m_polygon;
    std::optional<std::array<double, 2>> m_cloneFrom;  // the source; an offset once a stroke fixed it
    std::optional<std::array<double, 2>> m_cloneOffset;
    std::optional<Box> m_box;
    bool m_placing = false;  // the box holds a picture that has no step in the history yet
    std::optional<std::array<double, 4>> m_crop;  // x, y, w, h
    bool m_cropTurned = false, m_levelling = false;  // the picture was turned for it, which is no step yet; a line is to be drawn
    bool m_cropFlip = false;                         // the triangle and the spiral the other way
    struct Typed { qd::Json text; std::size_t caret = 0, anchor = 0; };  // the text as it was, to go back to
    struct Typing {
        std::uint32_t id = 0;
        double x = 0, y = 0, width = 0, height = 0;
        std::string text, was;             // was: when it was opened
        bool made = false;
        std::size_t caret = 0, anchor = 0;  // letters; what is between them is chosen
        qd::Json next = qd::Json::object();  // a look for what is typed at the caret
        std::vector<Typed> before;
        std::optional<std::array<double, 2>> along;  // where up and down keep going to
        int moved = 0, pressed = -1000, presses = 0;
        std::size_t pressedAt = 0;
    };
    std::optional<Typing> m_typing;
    qd::Json m_type = startType();          // the next text
    qd::Json m_places, m_shapes, m_typeStyles;
    std::pair<std::uint64_t, std::uint32_t> m_placesOf{~0ull, 0};
    std::map<std::string, qd::Json> m_fontStyles, m_fontFeatures;
    std::map<std::string, Pixels> m_glyphPictures;  // one byte a pixel
    std::vector<std::pair<unsigned, char32_t>> m_glyphsUsed;
    std::string m_glyphsOnly, m_shapesOf;
    int m_glyphsMade = 0, m_charStyle = -1, m_paraStyle = -1;
    float m_glyphSize = 44, m_glyphScroll = 0, m_characterScroll = 0, m_paragraphScroll = 0, m_charStyleScroll = 0, m_paraStyleScroll = 0;

    std::optional<RawWork> m_raw;
    PluginWork m_plugin;
    qd::Json m_plugins = qd::Json::array();
    std::future<std::string> m_pluginSearch;
    std::future<std::pair<qd_photo_raw*, std::string>> m_cameraOpens;
    std::string m_cameraPath;
    qd::Json m_rawTable, m_rawKept, m_rawLast, m_rawCopied, m_rawLiked = qd::Json::array();
    std::map<std::uint64_t, qd::Json> m_rawVersions;  // by document
    std::map<int, Pixels> m_rawWheels;
    std::optional<Field> m_field;
    std::optional<opening::Opening> m_about;  // open while it holds one
    double m_aboutBorn = 0;
    std::optional<Style> m_style;
    qd::Json m_styleCopied;
    std::vector<std::uint32_t> m_fxFolded;  // layers whose effects are not listed under them
    std::optional<Form> m_form;
    bool m_formDirty = false;
    std::vector<Popup> m_popups;
    std::string m_toast;
    int m_toastLeft = 0;
    std::optional<std::pair<std::uint32_t, float>> m_layerDrag;  // which, and where the pointer is
    std::array<double, 2> m_dropAt{};  // parent, index
};

inline bool inside(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }
inline std::string fileOf(const std::string& path) { return path.substr(path.find_last_of("/\\") + 1); }  // its name without the folders
std::string hexOf(int r, int g, int b);
std::string hexOfHsb(double hue, double saturation, double brightness);
std::array<int, 3> rgbOf(const std::string& hex);
std::string trimmed(double v, int digits);
qd::Json object(std::initializer_list<std::pair<const char*, qd::Json>> items);

}  // namespace foto
