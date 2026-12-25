#pragma once
// Draft Core engine (EffectDraft Suite) - workspace & docking model.
//
// The engine owns the workspace (like Adobe's shared workspace module): which panels exist,
// how they are docked, the preset workspaces (Edit, Color, Audio...), and docking rules.
// The UI shell (native or HTML) only *draws* the rectangles computed here and forwards
// drag & drop. This keeps every EffectDraft Suite app behaving identically.
//
// Layout tree:
//   Split  { horizontal|vertical, children[], ratios[] }
//   Stack  { panels[] (tabs), active }
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "qd/core/Json.h"

namespace qd::ws {

struct PanelType {
    std::string id;          // "timeline", "program", "effects", ...
    std::string title;       // "Timeline"
    std::string kind;        // "native" (engine-drawn) | "web" (HTML panel, see PanelManifest)
    int minWidth = 220, minHeight = 120;
    std::vector<std::string> apps; // apps that offer it: "effect", "motion", "foto", "sound" (empty = all)
};

// A divider stops here: a panel of a wider minimum may be made as small as this by hand, and goes back when there is room.
inline constexpr int kNarrowest = 140, kLowest = 90;

struct Rect { int x = 0, y = 0, w = 0, h = 0; };

struct Node {
    enum class Type { Split, Stack } type = Type::Stack;
    bool horizontal = true;              // Split: children laid out left->right (true) or top->bottom
    std::vector<std::unique_ptr<Node>> children;
    std::vector<float> ratios;           // Split: sizes, sum = 1
    std::vector<std::string> panels;     // Stack: tab order
    int active = 0;                      // Stack: visible tab
    float stripWidth = 0;                // Stack of tools: the width it was pulled to, px (0 = one column)
};

// Center: a tab in the group; Left..Bottom: beside the group; Outer*: along the whole frame's edge (board "Docking").
enum class DockZone { Center, Left, Right, Top, Bottom, OuterLeft, OuterRight, OuterTop, OuterBottom };

struct PanelRect { std::string panel; Rect rect; bool visible; std::string stackPath; };
struct DropTarget { std::string stackPath; DockZone zone; Rect highlight; };
// The space between two neighbours of a split: dragging it resizes both.
struct Gap { std::string splitPath; int index; bool horizontal; Rect rect; };

// Board "Docking": 4 px between groups, edge drop zones, the frame's outer edge band.
inline constexpr int kGutter = 4;
inline constexpr float kEdgeZoneX = 0.26f, kEdgeZoneY = 0.30f;  // share of a group's width / height
inline constexpr float kCentrePreview = 0.44f;                   // the tab-drop preview: centred box of this share
inline constexpr int kOuterBand = 14;                            // px along the frame's edge

class Workspace {
public:
    std::string name;
    std::unique_ptr<Node> root;

    Workspace() = default;
    Workspace(const Workspace& o);
    Workspace& operator=(const Workspace& o);

    // Panel rectangles for a window of the given size (splitters take `gutter` pixels). Every group keeps the
    // minimum size of its panels (panelTypes) while the window has room for it.
    std::vector<PanelRect> layout(int width, int height, int gutter = 1) const;
    std::vector<Gap> gaps(int width, int height, int gutter = kGutter) const;
    // Which drop zone is under the mouse while dragging a panel (like Adobe's drop-zone overlay).
    std::optional<DropTarget> dropTargetAt(int width, int height, int x, int y, int gutter = 1) const;
    // Move/insert a panel next to (or into) a stack; stackPath is ignored for the Outer zones. Empty stacks/splits
    // are collapsed.
    bool dock(const std::string& panel, const std::string& stackPath, DockZone zone);
    bool close(const std::string& panel);
    bool activate(const std::string& panel);
    bool contains(const std::string& panel) const;
    // Opens a panel that is not in the workspace as a tab of the stack holding `near` (or of the largest stack).
    bool open(const std::string& panel, const std::string& near = {});
    // Moves a tab to position `index` of its own stack.
    bool moveTab(const std::string& panel, int index);
    // Drag a splitter: set ratio of child `index` inside the split at `splitPath`.
    bool resize(const std::string& splitPath, int index, float ratio);
    // Drag a splitter to `position` px (x for a row, y for a column) in a width x height window: both neighbours
    // change, neither goes below its minimum size.
    bool resizeTo(const std::string& splitPath, int index, int position, int width, int height, int gutter = kGutter);
    // Double-click on a gap: the two neighbours share their space equally.
    bool equalize(const std::string& splitPath, int index);

    Json toJson() const;
    static Result<Workspace> fromJson(const Json& j);

private:
    Node* nodeAt(const std::string& path) const;
};

// Built-in panel catalogue and preset workspaces for an app ("effect", "motion", "foto", "sound").
const std::vector<PanelType>& panelTypes();
const PanelType* findPanelType(const std::string& id);
std::vector<std::string> presetNames(const std::string& app);
Result<Workspace> preset(const std::string& app, const std::string& name);

// ---------------------------------------------------------------- HTML panels (UXP-style)
// A web panel is a folder with panel.json + HTML/CSS/JS, loaded by the shell in a WebView
// (WebView2 / WKWebView). It talks to the engine only through the JSON bridge.
struct PanelManifest {
    std::string id, name, version, main;     // main = "index.html"
    std::vector<std::string> hosts;          // apps it can dock in
    std::vector<std::string> permissions;    // "project.read", "project.write", "fs", "network", "render"
    int minWidth = 240, minHeight = 160;
    std::string folder;
};
Result<PanelManifest> loadPanelManifest(const std::string& folder);
std::vector<PanelManifest> scanPanels(const std::string& panelsRoot);

} // namespace qd::ws
