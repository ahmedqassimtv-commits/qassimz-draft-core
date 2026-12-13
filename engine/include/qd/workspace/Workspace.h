#pragma once
// Draft Core engine (Qassimz Draft) - workspace & docking model.
//
// The engine owns the workspace (like Adobe's shared workspace module): which panels exist,
// how they are docked, the preset workspaces (Edit, Color, Audio...), and docking rules.
// The UI shell (native or HTML) only *draws* the rectangles computed here and forwards
// drag & drop. This keeps every Qassimz Draft app behaving identically.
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

struct Rect { int x = 0, y = 0, w = 0, h = 0; };

struct Node {
    enum class Type { Split, Stack } type = Type::Stack;
    bool horizontal = true;              // Split: children laid out left->right (true) or top->bottom
    std::vector<std::unique_ptr<Node>> children;
    std::vector<float> ratios;           // Split: sizes, sum = 1
    std::vector<std::string> panels;     // Stack: tab order
    int active = 0;                      // Stack: visible tab
};

enum class DockZone { Center, Left, Right, Top, Bottom };

struct PanelRect { std::string panel; Rect rect; bool visible; std::string stackPath; };
struct DropTarget { std::string stackPath; DockZone zone; Rect highlight; };

class Workspace {
public:
    std::string name;
    std::unique_ptr<Node> root;

    Workspace() = default;
    Workspace(const Workspace& o);
    Workspace& operator=(const Workspace& o);

    // Panel rectangles for a window of the given size (splitters take `gutter` pixels).
    std::vector<PanelRect> layout(int width, int height, int gutter = 1) const;
    // Which drop zone is under the mouse while dragging a panel (like Adobe's drop-zone overlay).
    std::optional<DropTarget> dropTargetAt(int width, int height, int x, int y) const;
    // Move/insert a panel next to (or into) a stack. Empty stacks/splits are collapsed.
    bool dock(const std::string& panel, const std::string& stackPath, DockZone zone);
    bool close(const std::string& panel);
    bool activate(const std::string& panel);
    bool contains(const std::string& panel) const;
    // Drag a splitter: set ratio of child `index` inside the split at `splitPath`.
    bool resize(const std::string& splitPath, int index, float ratio);

    Json toJson() const;
    static Result<Workspace> fromJson(const Json& j);

private:
    Node* nodeAt(const std::string& path) const;
};

// Built-in panel catalogue and preset workspaces for an app ("effect", "motion", "foto", "sound").
const std::vector<PanelType>& panelTypes();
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
