#include "qd/workspace/Workspace.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>

namespace qd::ws {

namespace {

std::unique_ptr<Node> cloneNode(const Node& n) {
    auto c = std::make_unique<Node>();
    c->type = n.type;
    c->horizontal = n.horizontal;
    c->ratios = n.ratios;
    c->panels = n.panels;
    c->active = n.active;
    c->stripWidth = n.stripWidth;
    for (const auto& ch : n.children) c->children.push_back(cloneNode(*ch));
    return c;
}

std::unique_ptr<Node> stack(std::vector<std::string> panels) {
    auto n = std::make_unique<Node>();
    n->type = Node::Type::Stack;
    n->panels = std::move(panels);
    return n;
}

std::unique_ptr<Node> split(bool horizontal, std::vector<float> ratios, std::vector<std::unique_ptr<Node>> kids) {
    auto n = std::make_unique<Node>();
    n->type = Node::Type::Split;
    n->horizontal = horizontal;
    float sum = 0;
    for (float r : ratios) sum += r;
    for (float& r : ratios) r /= sum;
    n->ratios = std::move(ratios);
    n->children = std::move(kids);
    return n;
}

template <typename... T>
std::vector<std::unique_ptr<Node>> kids(T&&... n) {
    std::vector<std::unique_ptr<Node>> v;
    (v.push_back(std::forward<T>(n)), ...);
    return v;
}

std::string childPath(const std::string& p, size_t i) { return p.empty() ? std::to_string(i) : p + "/" + std::to_string(i); }

// The smallest width / height a node asks its neighbours for: a stack the largest minimum of its panels, a split the
// largest minimum of its children - in both directions. A split does not ask for the sum along its axis, because that
// made a group grow when a panel was docked inside it: Effects dropped under Properties pushed the whole top row down
// and left the timeline a sliver. The place a panel is dropped on is the only place that gives it room.
// A panel's own minimum is the room it asks for when it is put somewhere; a divider may go on past it, as far as these,
// so that seven panels in one group do not nail it to the widest of them.

std::pair<int, int> minSize(const Node& n) {
    if (n.type == Node::Type::Stack) {
        int w = 0, h = 0;
        for (const auto& p : n.panels) {
            const PanelType* t = findPanelType(p);
            w = std::max(w, std::min(t ? t->minWidth : kNarrowest, kNarrowest));
            h = std::max(h, std::min(t ? t->minHeight : kLowest, kLowest));
        }
        return {w, h};
    }
    int w = 0, h = 0;
    for (const auto& c : n.children) {
        const auto [cw, ch] = minSize(*c);
        w = std::max(w, cw);
        h = std::max(h, ch);
    }
    return {w, h};
}

// A strip of tools keeps its own width whatever the window's: one column of buttons, or as many as it has been pulled out to.
bool isStrip(const Node& n) { return n.type == Node::Type::Stack && n.panels.size() == 1 && n.panels[0] == "tools"; }

// Each child's length along a split of `total` px: its ratio, then raised to its minimum, the space taken from the
// children that have room above theirs (in proportion to that room). When the minimums do not fit at all, the
// ratios alone decide.
std::vector<int> childLengths(const Node& n, int total) {
    const size_t count = n.children.size();
    std::vector<double> len(count), mins(count);
    double minSum = 0;
    for (size_t i = 0; i < count; ++i) {
        len[i] = total * double(n.ratios[i]);
        const auto [w, h] = minSize(*n.children[i]);
        mins[i] = n.horizontal ? w : h;
        minSum += mins[i];
    }
    if (n.horizontal && minSum <= total) {
        double strips = 0, others = 0;
        const auto wide = [&](size_t i) { return std::clamp(double(n.children[i]->stripWidth), mins[i], std::max(mins[i], mins[i] + total - minSum)); };
        for (size_t i = 0; i < count; ++i) (isStrip(*n.children[i]) ? strips : others) += isStrip(*n.children[i]) ? wide(i) : len[i];
        if (strips > 0 && others > 0)
            for (size_t i = 0; i < count; ++i) len[i] = isStrip(*n.children[i]) ? wide(i) : len[i] * (total - strips) / others;
    }
    if (minSum <= total) {
        for (int pass = 0; pass < 8; ++pass) {
            double need = 0, room = 0;
            for (size_t i = 0; i < count; ++i) {
                if (len[i] < mins[i]) need += mins[i] - len[i];
                else room += len[i] - mins[i];
            }
            if (need <= 1e-6 || room <= 1e-6) break;
            const double k = std::min(1.0, need / room);
            for (size_t i = 0; i < count; ++i) {
                if (len[i] < mins[i]) len[i] = mins[i];
                else len[i] -= (len[i] - mins[i]) * k;
            }
        }
    }
    std::vector<int> out(count);
    int used = 0;
    for (size_t i = 0; i + 1 < count; ++i) { out[i] = int(std::lround(len[i])); used += out[i]; }
    if (count) out[count - 1] = total - used;
    return out;
}

void layoutRec(const Node& n, Rect r, int gutter, const std::string& path, std::vector<PanelRect>& out,
               std::vector<Gap>* gaps = nullptr) {
    if (n.type == Node::Type::Stack) {
        for (size_t i = 0; i < n.panels.size(); ++i)
            out.push_back({n.panels[i], r, static_cast<int>(i) == n.active, path});
        return;
    }
    const int count = static_cast<int>(n.children.size());
    const int total = (n.horizontal ? r.w : r.h) - gutter * std::max(0, count - 1);
    const std::vector<int> sizes = childLengths(n, std::max(0, total));
    int pos = n.horizontal ? r.x : r.y;
    for (int i = 0; i < count; ++i) {
        const int size = sizes[static_cast<size_t>(i)];
        Rect cr = n.horizontal ? Rect{pos, r.y, size, r.h} : Rect{r.x, pos, r.w, size};
        layoutRec(*n.children[static_cast<size_t>(i)], cr, gutter, childPath(path, static_cast<size_t>(i)), out, gaps);
        pos += size;
        if (gaps && i + 1 < count)
            gaps->push_back({path, i, n.horizontal, n.horizontal ? Rect{pos, r.y, gutter, r.h} : Rect{r.x, pos, r.w, gutter}});
        pos += gutter;
    }
}

// The rectangle `target` gets when `n` is laid out in `r`.
bool rectOf(const Node& n, const Node* target, Rect r, int gutter, Rect& out) {
    if (&n == target) { out = r; return true; }
    if (n.type == Node::Type::Stack) return false;
    const int count = static_cast<int>(n.children.size());
    const std::vector<int> sizes = childLengths(n, std::max(0, (n.horizontal ? r.w : r.h) - gutter * (count - 1)));
    int pos = n.horizontal ? r.x : r.y;
    for (int i = 0; i < count; ++i) {
        const int size = sizes[static_cast<size_t>(i)];
        const Rect cr = n.horizontal ? Rect{pos, r.y, size, r.h} : Rect{r.x, pos, r.w, size};
        if (rectOf(*n.children[static_cast<size_t>(i)], target, cr, gutter, out)) return true;
        pos += size + gutter;
    }
    return false;
}

bool removePanel(Node& n, const std::string& panel) {
    if (n.type == Node::Type::Stack) {
        auto it = std::find(n.panels.begin(), n.panels.end(), panel);
        if (it == n.panels.end()) return false;
        int idx = static_cast<int>(it - n.panels.begin());
        n.panels.erase(it);
        if (n.active >= idx && n.active > 0) --n.active;
        return true;
    }
    for (auto& c : n.children) if (removePanel(*c, panel)) return true;
    return false;
}

// Remove empty stacks and collapse splits with a single child.
void collapse(std::unique_ptr<Node>& n) {
    if (n->type == Node::Type::Stack) return;
    for (auto& c : n->children) collapse(c);
    for (size_t i = n->children.size(); i-- > 0;) {
        Node& c = *n->children[i];
        bool empty = (c.type == Node::Type::Stack && c.panels.empty()) || (c.type == Node::Type::Split && c.children.empty());
        if (empty) {
            n->children.erase(n->children.begin() + static_cast<ptrdiff_t>(i));
            n->ratios.erase(n->ratios.begin() + static_cast<ptrdiff_t>(i));
        }
    }
    float sum = 0;
    for (float r : n->ratios) sum += r;
    if (sum > 0) for (float& r : n->ratios) r /= sum;
    if (n->children.size() == 1) {
        auto only = std::move(n->children[0]);
        n = std::move(only);
    }
}

Node* findParent(Node* root, Node* target, size_t& index) {
    if (root->type != Node::Type::Split) return nullptr;
    for (size_t i = 0; i < root->children.size(); ++i) {
        if (root->children[i].get() == target) { index = i; return root; }
        if (Node* p = findParent(root->children[i].get(), target, index)) return p;
    }
    return nullptr;
}

Json nodeToJson(const Node& n) {
    Json j = Json::object();
    if (n.type == Node::Type::Stack) {
        j["stack"] = Json::array();
        for (const auto& p : n.panels) j["stack"].push(p);
        j["active"] = n.active;
        if (n.stripWidth > 0) j["width"] = n.stripWidth;
    } else {
        j["split"] = n.horizontal ? "horizontal" : "vertical";
        Json r = Json::array(), c = Json::array();
        for (float v : n.ratios) r.push(v);
        for (const auto& ch : n.children) c.push(nodeToJson(*ch));
        j["ratios"] = std::move(r);
        j["children"] = std::move(c);
    }
    return j;
}

Result<std::unique_ptr<Node>> nodeFromJson(const Json& j) {
    if (j.contains("stack")) {
        std::vector<std::string> ps;
        for (const auto& p : j.at("stack").asArray()) ps.push_back(p.asString());
        auto n = stack(ps);
        n->active = static_cast<int>(j.at("active").asInt());
        n->stripWidth = float(std::clamp(j.at("width").asNumber(0), 0.0, 4000.0));
        return n;
    }
    if (!j.contains("split")) return makeError("workspace node needs 'stack' or 'split'");
    std::vector<float> r;
    for (const auto& v : j.at("ratios").asArray()) r.push_back(static_cast<float>(v.asNumber()));
    std::vector<std::unique_ptr<Node>> ch;
    for (const auto& c : j.at("children").asArray()) {
        auto cn = nodeFromJson(c);
        if (!cn) return cn.error();
        ch.push_back(std::move(cn.value()));
    }
    if (r.size() != ch.size() || ch.empty()) return makeError("workspace split ratios/children mismatch");
    return split(j.at("split").asString() == "horizontal", r, std::move(ch));
}

} // namespace

// ---------------------------------------------------------------- Workspace
Workspace::Workspace(const Workspace& o) : name(o.name), root(o.root ? cloneNode(*o.root) : nullptr) {}
Workspace& Workspace::operator=(const Workspace& o) {
    if (this != &o) { name = o.name; root = o.root ? cloneNode(*o.root) : nullptr; }
    return *this;
}

std::vector<PanelRect> Workspace::layout(int width, int height, int gutter) const {
    std::vector<PanelRect> out;
    if (root) layoutRec(*root, {0, 0, width, height}, gutter, "", out);
    return out;
}

std::vector<Gap> Workspace::gaps(int width, int height, int gutter) const {
    std::vector<PanelRect> rects;
    std::vector<Gap> out;
    if (root) layoutRec(*root, {0, 0, width, height}, gutter, "", rects, &out);
    return out;
}

Node* Workspace::nodeAt(const std::string& path) const {
    Node* n = root.get();
    if (!n) return nullptr;
    std::stringstream ss(path);
    std::string part;
    while (std::getline(ss, part, '/')) {
        if (part.empty()) continue;
        size_t i = std::stoul(part);
        if (n->type != Node::Type::Split || i >= n->children.size()) return nullptr;
        n = n->children[i].get();
    }
    return n;
}

std::optional<DropTarget> Workspace::dropTargetAt(int width, int height, int x, int y, int gutter) const {
    if (x < 0 || y < 0 || x >= width || y >= height) return std::nullopt;
    // The frame's outer edge: docks across the whole width or height (a band of kOuterBand px is previewed).
    if (x < kOuterBand) return DropTarget{"", DockZone::OuterLeft, {0, 0, kOuterBand, height}};
    if (x >= width - kOuterBand) return DropTarget{"", DockZone::OuterRight, {width - kOuterBand, 0, kOuterBand, height}};
    if (y < kOuterBand) return DropTarget{"", DockZone::OuterTop, {0, 0, width, kOuterBand}};
    if (y >= height - kOuterBand) return DropTarget{"", DockZone::OuterBottom, {0, height - kOuterBand, width, kOuterBand}};
    for (const auto& pr : layout(width, height, gutter)) {
        if (!pr.visible) continue;
        const Rect& r = pr.rect;
        if (x < r.x || y < r.y || x >= r.x + r.w || y >= r.y + r.h) continue;
        const float u = (x - r.x) / float(std::max(1, r.w)), v = (y - r.y) / float(std::max(1, r.h));
        const int ew = int(std::lround(r.w * kEdgeZoneX)), eh = int(std::lround(r.h * kEdgeZoneY));
        // An edge zone splits the group on that side; the nearest edge wins where two zones meet.
        const float dl = u / kEdgeZoneX, dr = (1 - u) / kEdgeZoneX, dt = v / kEdgeZoneY, db = (1 - v) / kEdgeZoneY;
        const float m = std::min({dl, dr, dt, db});
        DropTarget t{pr.stackPath, DockZone::Center, r};
        if (m >= 1) {  // the centre: a tab in this group
            const int cw = int(std::lround(r.w * kCentrePreview)), ch = int(std::lround(r.h * kCentrePreview));
            t.highlight = {r.x + (r.w - cw) / 2, r.y + (r.h - ch) / 2, cw, ch};
        } else if (m == dl) { t.zone = DockZone::Left; t.highlight = {r.x, r.y, ew, r.h}; }
        else if (m == dr) { t.zone = DockZone::Right; t.highlight = {r.x + r.w - ew, r.y, ew, r.h}; }
        else if (m == dt) { t.zone = DockZone::Top; t.highlight = {r.x, r.y, r.w, eh}; }
        else { t.zone = DockZone::Bottom; t.highlight = {r.x, r.y + r.h - eh, r.w, eh}; }
        return t;
    }
    return std::nullopt;
}

bool Workspace::contains(const std::string& panel) const {
    for (const auto& pr : layout(1000, 1000)) if (pr.panel == panel) return true;
    return false;
}

bool Workspace::dock(const std::string& panel, const std::string& stackPath, DockZone zone) {
    if (zone == DockZone::OuterLeft || zone == DockZone::OuterRight || zone == DockZone::OuterTop || zone == DockZone::OuterBottom) {
        if (!root) return false;
        removePanel(*root, panel);
        collapse(root);
        if (!root || (root->type == Node::Type::Stack && root->panels.empty())) {
            root = stack({panel});
            return true;
        }
        const bool horizontal = zone == DockZone::OuterLeft || zone == DockZone::OuterRight;
        const bool before = zone == DockZone::OuterLeft || zone == DockZone::OuterTop;
        // The new group takes the share its minimum size asks for in a 1920 x 1080 frame (at least 20 %).
        const PanelType* t = findPanelType(panel);
        const float share = std::clamp((horizontal ? (t ? t->minWidth : 240) / 1920.0f : (t ? t->minHeight : 160) / 1080.0f), 0.2f, 0.5f);
        std::unique_ptr<Node> old = std::move(root);
        root = before ? split(horizontal, {share, 1 - share}, kids(stack({panel}), std::move(old)))
                      : split(horizontal, {1 - share, share}, kids(std::move(old), stack({panel})));
        collapse(root);
        return true;
    }
    Node* target = nodeAt(stackPath);
    if (!target || target->type != Node::Type::Stack) return false;
    if (zone == DockZone::Center && std::find(target->panels.begin(), target->panels.end(), panel) != target->panels.end()) {
        activate(panel);
        return true;
    }
    if (zone != DockZone::Center && target->panels.size() == 1 && target->panels[0] == panel) return false; // onto itself
    removePanel(*root, panel);
    if (zone == DockZone::Center) {
        target->panels.push_back(panel);
        target->active = static_cast<int>(target->panels.size()) - 1;
    } else {
        const bool horizontal = zone == DockZone::Left || zone == DockZone::Right;
        const bool before = zone == DockZone::Left || zone == DockZone::Top;
        size_t idx = 0;
        Node* parent = findParent(root.get(), target, idx);
        {
            // The two share the target's own place, also when its split runs the same way: put beside it in that split,
            // the newcomer would take part in sharing the whole row and move groups nobody touched.
            // Replace target with a new split [target, new] (or [new, target]).
            std::unique_ptr<Node>* slot = parent ? &parent->children[idx] : &root;
            std::unique_ptr<Node> old = std::move(*slot);
            auto ns = stack({panel});
            *slot = before ? split(horizontal, {0.5f, 0.5f}, kids(std::move(ns), std::move(old)))
                           : split(horizontal, {0.5f, 0.5f}, kids(std::move(old), std::move(ns)));
        }
    }
    collapse(root);
    return true;
}

bool Workspace::close(const std::string& panel) {
    if (!root || !removePanel(*root, panel)) return false;
    collapse(root);
    return true;
}

bool Workspace::activate(const std::string& panel) {
    std::function<bool(Node&)> rec = [&](Node& n) {
        if (n.type == Node::Type::Stack) {
            auto it = std::find(n.panels.begin(), n.panels.end(), panel);
            if (it == n.panels.end()) return false;
            n.active = static_cast<int>(it - n.panels.begin());
            return true;
        }
        for (auto& c : n.children) if (rec(*c)) return true;
        return false;
    };
    return root && rec(*root);
}

bool Workspace::resize(const std::string& splitPath, int index, float ratio) {
    Node* n = nodeAt(splitPath);
    if (!n || n->type != Node::Type::Split || index < 0 || index + 1 >= static_cast<int>(n->children.size())) return false;
    // Moving a splitter trades space between child `index` and `index + 1`.
    float pair = n->ratios[static_cast<size_t>(index)] + n->ratios[static_cast<size_t>(index) + 1];
    float r = std::clamp(ratio, 0.03f, pair - 0.03f);
    n->ratios[static_cast<size_t>(index) + 1] = pair - r;
    n->ratios[static_cast<size_t>(index)] = r;
    return true;
}

namespace {
// The app whose presets include this workspace name: the catalogue of panels is per app, and so is the board layout.
const char* appOf(const std::string& name) {
    for (const char* app : {"effect", "motion", "foto", "sound"})
        for (const auto& n : presetNames(app))
            if (n == name) return app;
    return "";
}

}  // namespace

bool Workspace::open(const std::string& panel, const std::string& near) {
    if (!root) {
        root = stack({panel});
        return true;
    }
    if (contains(panel)) return activate(panel);
    // Where the board puts the panel. A monitor opens beside the Program monitor, a panel of the right column opens in
    // the right column - the largest stack is only the last resort, for a panel the board does not place at all. Without
    // this every panel opened from the Window menu landed in the timeline's tabs, which is nowhere.
    std::string path;
    if (const char* app = appOf(name); *app) {
        if (auto home = preset(app, name); home) {
            for (const auto& pr : home.value().layout(1920, 1080))
                if (pr.panel == panel) {
                    path = pr.stackPath;
                    break;
                }
        }
    }
    if (path.empty() && !near.empty())
        for (const auto& pr : layout(1920, 1080))
            if (pr.panel == near) {
                path = pr.stackPath;
                break;
            }
    if (path.empty()) {
        int bestArea = -1;
        for (const auto& pr : layout(1920, 1080))
            if (pr.visible && pr.rect.w * pr.rect.h > bestArea) { bestArea = pr.rect.w * pr.rect.h; path = pr.stackPath; }
    }
    Node* target = nodeAt(path);
    if (!target || target->type != Node::Type::Stack) return false;
    target->panels.push_back(panel);
    target->active = static_cast<int>(target->panels.size()) - 1;
    return true;
}

bool Workspace::moveTab(const std::string& panel, int index) {
    std::function<bool(Node&)> rec = [&](Node& n) {
        if (n.type == Node::Type::Stack) {
            auto it = std::find(n.panels.begin(), n.panels.end(), panel);
            if (it == n.panels.end()) return false;
            n.panels.erase(it);
            const int at = std::clamp(index, 0, static_cast<int>(n.panels.size()));
            n.panels.insert(n.panels.begin() + at, panel);
            n.active = at;
            return true;
        }
        for (auto& c : n.children) if (rec(*c)) return true;
        return false;
    };
    return root && rec(*root);
}

bool Workspace::resizeTo(const std::string& splitPath, int index, int position, int width, int height, int gutter) {
    Node* n = nodeAt(splitPath);
    if (!n || n->type != Node::Type::Split || index < 0 || index + 1 >= static_cast<int>(n->children.size())) return false;
    Rect area{};
    if (!rectOf(*root, n, {0, 0, width, height}, gutter, area)) return false;
    const int count = static_cast<int>(n->children.size());
    const std::vector<int> lens = childLengths(*n, std::max(0, (n->horizontal ? area.w : area.h) - gutter * (count - 1)));
    int start = n->horizontal ? area.x : area.y;
    for (int i = 0; i < index; ++i) start += lens[static_cast<size_t>(i)] + gutter;
    const size_t a = static_cast<size_t>(index), b = a + 1;
    if (n->horizontal && (isStrip(*n->children[a]) || isStrip(*n->children[b]))) {
        // An edge of the tool strip pulls it wider or narrower. At one column it cannot give any more, and the panel on
        // its other side gives instead: the strip is pushed along.
        std::vector<int> to = lens;
        const int want = position - (start + lens[a]);
        const size_t grows = want > 0 ? a : b;
        int left = std::abs(want);
        for (int k = 0; k < 2 && left > 0; ++k) {
            const int at = want > 0 ? int(b) + k : int(a) - k;
            if (at < 0 || at >= count || (k == 1 && !isStrip(*n->children[want > 0 ? b : a]))) break;
            const int gives = std::min(left, std::max(0, to[size_t(at)] - minSize(*n->children[size_t(at)]).first));
            to[size_t(at)] -= gives;
            to[grows] += gives;
            left -= gives;
        }
        double ratios = 0, others = 0;
        for (size_t i = 0; i < to.size(); ++i)
            if (!isStrip(*n->children[i])) ratios += n->ratios[i], others += to[i];
        for (size_t i = 0; i < to.size(); ++i)
            if (isStrip(*n->children[i])) n->children[i]->stripWidth = float(to[i]);
            else if (others > 0) n->ratios[i] = float(ratios * to[i] / others);
        return true;
    }
    const int span = lens[a] + lens[b];  // both children together
    if (span <= 0) return false;
    const auto [aw, ah] = minSize(*n->children[a]);
    const auto [bw, bh] = minSize(*n->children[b]);
    const int minA = std::min(n->horizontal ? aw : ah, span), minB = n->horizontal ? bw : bh;
    const int lenA = std::clamp(position - start, minA, std::max(minA, span - minB));
    const float pair = n->ratios[a] + n->ratios[b];
    n->ratios[a] = pair * float(lenA) / float(span);
    n->ratios[b] = pair - n->ratios[a];
    return true;
}

bool Workspace::equalize(const std::string& splitPath, int index) {
    Node* n = nodeAt(splitPath);
    if (!n || n->type != Node::Type::Split || index < 0 || index + 1 >= static_cast<int>(n->children.size())) return false;
    const float half = (n->ratios[static_cast<size_t>(index)] + n->ratios[static_cast<size_t>(index) + 1]) / 2;
    n->ratios[static_cast<size_t>(index)] = n->ratios[static_cast<size_t>(index) + 1] = half;
    return true;
}

Json Workspace::toJson() const {
    Json j = Json::object();
    j["name"] = name;
    if (root) j["layout"] = nodeToJson(*root);
    return j;
}

Result<Workspace> Workspace::fromJson(const Json& j) {
    Workspace w;
    w.name = j.at("name").asString();
    auto n = nodeFromJson(j.at("layout"));
    if (!n) return n.error();
    w.root = std::move(n.value());
    return w;
}

// ---------------------------------------------------------------- catalogue & presets
const std::vector<PanelType>& panelTypes() {
    static const std::vector<PanelType> types = {
        // shared (minimum sizes: board "Docking", table MINIMUM PANEL SIZES)
        {"project", "Project", "native", 220, 160, {}},          {"media_browser", "Media Browser", "native", 220, 160, {}},
        {"effects", "Effects", "native", 220, 200, {}},          {"history", "History", "native", 200, 120, {}},
        {"info", "Info", "native", 200, 120, {}},                {"markers", "Markers", "native", 200, 120, {}},
        {"libraries", "Libraries", "web", 240, 200, {}},         {"learn", "Learn", "web", 260, 200, {}},
        {"home", "Home", "web", 600, 400, {}},
        // FilmDraft Pro (editing): the panels of its Window menu
        {"source", "Source", "native", 320, 220, {"effect"}},     {"program", "Program", "native", 320, 220, {"effect"}},
        {"reference_monitor", "Reference Monitor", "native", 320, 220, {"effect"}},
        {"timeline", "Timeline", "native", 480, 160, {"effect", "motion"}}, {"tools", "Tools", "native", 48, 120, {"effect", "foto"}},
        {"audio_meters", "Audio Meters", "native", 36, 120, {"effect", "sound"}},
        {"effect_controls", "Effect Controls", "native", 360, 200, {"effect", "motion"}},
        {"properties", "Properties", "native", 260, 240, {"effect", "foto"}},
        {"lumetri_color", "Draft Color", "native", 260, 240, {"effect"}}, {"lut_library", "LUT Library", "native", 220, 200, {"effect"}},
        {"color_controls", "Color Controls", "native", 420, 190, {"effect"}}, {"clip_grid", "Clip Grid", "native", 180, 120, {"effect"}},
        {"scopes", "Draft Scopes", "native", 300, 200, {"effect"}},       {"essential_graphics", "Essential Graphics", "native", 260, 240, {"effect"}},
        {"essential_sound", "Essential Sound", "native", 220, 200, {"effect", "sound"}},
        {"spectral", "Spectral Repair", "native", 320, 200, {"effect", "sound"}},
        {"audio_mixer", "Audio Track Mixer", "native", 240, 220, {"effect", "sound"}},
        {"audio_clip_mixer", "Audio Clip Mixer", "native", 240, 220, {"effect"}},
        {"audio_clip_effect_editor", "Audio Clip Effect Editor", "native", 240, 200, {"effect"}},
        {"audio_track_effect_editor", "Audio Track Effect Editor", "native", 240, 200, {"effect"}},
        {"metadata", "Metadata", "native", 220, 160, {"effect"}},          {"events", "Events", "native", 200, 120, {"effect"}}, {"sequence_index", "Sequence Index", "native", 420, 160, {"effect"}},
        {"search", "Search", "native", 240, 180, {"effect"}}, {"progress", "Progress", "native", 200, 120, {"effect"}}, {"export_queue", "Export Queue", "native", 300, 200, {"effect"}},          {"text", "Text", "native", 260, 200, {"effect"}},
        {"timecode", "Timecode", "native", 200, 80, {"effect"}},           {"capture", "Capture", "native", 320, 220, {"effect"}},
        {"captions", "Captions", "native", 260, 200, {"effect"}},          {"graphics", "Graphics", "native", 260, 200, {"effect"}},
        {"graph_editor", "Graph Editor", "native", 400, 200, {"effect", "motion"}},
        {"storyboard", "Storyboard", "native", 400, 160, {"effect"}},     {"clip_inspector", "Clip Inspector", "native", 260, 200, {"effect"}},
        {"export_presets", "Export Presets", "native", 220, 200, {"effect", "motion", "sound"}},
        {"export_settings", "Export Settings", "native", 320, 300, {"effect", "motion", "sound"}},
        {"render_queue", "Render Queue", "native", 400, 140, {"effect", "motion"}}, {"export_preview", "Export Preview", "native", 320, 200, {"effect", "motion"}},
        // MotionDraft Pro
        {"composition", "Composition", "native", 320, 200, {"motion"}},   {"layer_timeline", "Layers", "native", 400, 160, {"motion"}},
        {"effects_presets", "Effects & Presets", "native", 220, 200, {"motion"}}, {"character", "Character", "native", 220, 200, {"motion", "foto"}},
        {"align", "Align", "native", 200, 100, {"motion", "foto"}},
        // FotoDraft
        {"canvas", "Canvas", "native", 320, 200, {"foto"}},              {"layers", "Layers", "native", 220, 200, {"foto"}},
        {"adjustments", "Adjustments", "native", 220, 160, {"foto"}},
        {"brushes", "Brushes", "native", 220, 160, {"foto"}},             {"color_picker", "Color", "native", 220, 160, {"foto"}},
        {"navigator", "Navigator", "native", 200, 140, {"foto"}},
        // AudioDraft
        {"files", "Files", "native", 220, 160, {"sound"}},               {"multitrack", "Multitrack Editor", "native", 400, 200, {"sound"}},
        {"waveform", "Waveform Editor", "native", 400, 200, {"sound"}},   {"spectral", "Spectral Display", "native", 400, 160, {"sound"}},
        {"effects_rack", "Effects Rack", "native", 260, 240, {"sound"}},  {"mixer", "Mixer", "native", 400, 200, {"sound"}},
    };
    return types;
}

const PanelType* findPanelType(const std::string& id) {
    if (id.rfind("bin:", 0) == 0) return findPanelType("project");  // one bin of the project, in a panel of its own
    for (const auto& t : panelTypes()) if (t.id == id) return &t;
    return nullptr;
}

std::vector<std::string> presetNames(const std::string& app) {
    if (app == "effect") return {"Editing", "Essentials", "Color", "Color with Timeline", "Audio", "Captions and Graphics", "Text-Based Editing", "Assembly", "Vertical", "Effects", "Logging", "Review", "All Panels", "Export"};
    if (app == "motion") return {"Standard", "Animation", "Effects"};
    if (app == "foto") return {"Essentials", "Painting", "Photography"};
    if (app == "sound") return {"Default", "Mixing", "Restoration"};
    return {};
}

Result<Workspace> preset(const std::string& app, const std::string& name) {
    Workspace w;
    w.name = name;
    // Ratios come from the md_tokens workspaceLayout values (designed at 1920 x 1080).
    if (app == "effect") {
        if (name == "Editing") {
            // Board "Main": the monitors row 392 px over the timeline row 426 px; Source 562 | Program 562 |
            // Properties 300 above Project 384 | Tools 48 (a 24 px button, 12 px either side) | Timeline 912 | Audio Meters 76.
            w.root = split(false, {392, 426}, kids(
                split(true, {562, 562, 300}, kids(stack({"source", "effect_controls", "audio_clip_mixer", "metadata"}),
                                                  stack({"program"}),
                                                  stack({"properties", "essential_graphics", "lumetri_color"}))),
                split(true, {384, 48, 912, 76}, kids(stack({"project", "media_browser", "effects", "markers", "history"}),
                                                     stack({"tools"}), stack({"timeline"}), stack({"audio_meters"})))));
        } else if (name == "Essentials") {
            // One monitor and what the eye is on: for a small screen and for beginning.
            w.root = split(false, {470, 348}, kids(
                split(true, {420, 900, 300}, kids(stack({"project", "media_browser", "effects"}), stack({"program", "source"}), stack({"properties", "effect_controls"}))),
                split(true, {48, 1300, 76}, kids(stack({"tools"}), stack({"timeline"}), stack({"audio_meters"})))));
        } else if (name == "Text-Based Editing") {
            // The words beside the picture, as high as the window over the timeline lets them be.
            w.root = split(false, {520, 298}, kids(
                split(true, {620, 760, 280}, kids(stack({"text", "project"}), stack({"program", "source"}), stack({"properties"}))),
                split(true, {48, 1300, 76}, kids(stack({"tools"}), stack({"timeline"}), stack({"audio_meters"})))));
        } else if (name == "Vertical") {
            // A tall picture down the side; the rest beside it.
            w.root = split(true, {1000, 440}, kids(
                split(false, {390, 428}, kids(split(true, {500, 480}, kids(stack({"project", "media_browser", "effects"}), stack({"properties", "effect_controls", "source"}))),
                                              split(true, {48, 900, 60}, kids(stack({"tools"}), stack({"timeline"}), stack({"audio_meters"}))))),
                stack({"program"})));
        } else if (name == "Logging") {
            // What the material is: watched and written down before any of it is laid on a timeline.
            w.root = split(true, {880, 560}, kids(
                split(false, {470, 348}, kids(stack({"source", "program"}), stack({"project", "media_browser"}))),
                split(false, {520, 298}, kids(stack({"metadata"}), stack({"markers", "info"})))));
        } else if (name == "Review") {
            // The picture as large as it gets, and what was said about it.
            w.root = split(false, {600, 218}, kids(
                split(true, {1240, 360}, kids(stack({"program"}), stack({"markers", "properties"}))),
                split(true, {1360, 76}, kids(stack({"timeline"}), stack({"audio_meters"})))));
        } else if (name == "All Panels") {
            w.root = split(true, {1120, 320}, kids(
                split(false, {392, 426}, kids(
                    split(true, {562, 562}, kids(stack({"source", "effect_controls", "audio_clip_mixer", "audio_mixer", "metadata", "text"}), stack({"program", "reference_monitor"}))),
                    split(true, {384, 48, 612, 76}, kids(stack({"project", "media_browser", "effects", "markers", "history", "info", "events"}), stack({"tools"}), stack({"timeline", "sequence_index", "spectral"}), stack({"audio_meters"}))))),
                stack({"properties", "essential_graphics", "essential_sound", "lumetri_color", "scopes", "captions", "progress", "timecode"})));
        } else if (name == "Assembly") {
            // Choosing takes and laying them down: the clips as large as they get beside the picture, over the timeline.
            w.root = split(false, {470, 348}, kids(
                split(true, {900, 700}, kids(stack({"project", "media_browser"}), stack({"program", "source"}))),
                split(true, {48, 1300, 76}, kids(stack({"tools"}), stack({"timeline"}), stack({"audio_meters"})))));
        } else if (name == "Color") {
            // Color Mode: the picture as large as it gets over its controls; the clip's numbers and the clips beside it.
            w.root = split(true, {1546, 370}, kids(
                split(false, {700, 236}, kids(stack({"program"}), stack({"color_controls"}))),
                split(false, {560, 376}, kids(stack({"properties", "scopes"}), stack({"clip_grid"})))));
        } else if (name == "Color with Timeline") {
            // Board "Color": Draft Scopes 330 | Program 764 over the timeline (470 / 348), Draft Color 330.
            w.root = split(true, {1098, 330}, kids(
                split(false, {470, 348}, kids(split(true, {330, 764}, kids(stack({"scopes"}), stack({"program"}))), stack({"timeline"}))),
                stack({"lumetri_color", "properties"})));
        } else if (name == "Effects") {
            w.root = split(false, {0.55f, 0.45f}, kids(
                split(true, {300, 700, 560}, kids(stack({"effects", "project"}), stack({"program"}), stack({"effect_controls"}))),
                split(true, {48, 1300, 76}, kids(stack({"tools"}), stack({"timeline"}), stack({"audio_meters"})))));
        } else if (name == "Audio") {
            // Board "Audio": the mixers 536 | Program 520 over the timeline (380 / 438), Audio Meters 44, Essential Sound 320.
            w.root = split(true, {1060, 44, 320}, kids(
                split(false, {380, 438}, kids(split(true, {536, 520}, kids(stack({"audio_mixer", "audio_clip_mixer"}), stack({"program"}))),
                                              stack({"timeline"}))),
                stack({"audio_meters"}), stack({"essential_sound", "properties"})));
        } else if (name == "Captions and Graphics") {
            // Board "Captions": Text 380 | Program 724 | Properties 320 over the timeline across the frame (440 / 378).
            w.root = split(false, {440, 378}, kids(
                split(true, {380, 724, 320}, kids(stack({"text", "captions", "graphics"}), stack({"program"}),
                                                  stack({"properties", "essential_graphics"}))),
                stack({"timeline"})));
        } else if (name == "Export") {
            w.root = split(true, {260, 1280, 380}, kids(stack({"export_presets"}),
                split(false, {0.78f, 0.22f}, kids(stack({"export_preview"}), stack({"render_queue"}))), stack({"export_settings"})));
        }
    } else if (app == "motion") {
        if (name == "Standard")
            w.root = split(false, {0.58f, 0.42f}, kids(
                split(true, {260, 1320, 340}, kids(stack({"project"}), stack({"composition"}), stack({"effects_presets", "character", "align"}))),
                stack({"layer_timeline"})));
        else if (name == "Animation")
            w.root = split(false, {0.5f, 0.5f}, kids(
                split(true, {0.7f, 0.3f}, kids(stack({"composition"}), stack({"effect_controls"}))), stack({"graph_editor", "layer_timeline"})));
        else if (name == "Effects")
            w.root = split(true, {260, 1320, 340}, kids(stack({"effects_presets"}),
                split(false, {0.6f, 0.4f}, kids(stack({"composition"}), stack({"layer_timeline"}))), stack({"effect_controls"})));
    } else if (app == "foto") {
        if (name == "Essentials" || name == "Photography")
            w.root = split(true, {40, 1540, 340}, kids(stack({"tools"}), stack({"canvas"}),
                split(false, {0.4f, 0.6f}, kids(stack({"properties", "adjustments", "color_picker"}), stack({"layers", "history"})))));
        else if (name == "Painting")
            w.root = split(true, {40, 1500, 380}, kids(stack({"tools"}), stack({"canvas"}),
                split(false, {0.5f, 0.5f}, kids(stack({"brushes", "color_picker"}), stack({"layers", "navigator"})))));
    } else if (app == "sound") {
        if (name == "Default")
            w.root = split(true, {260, 1360, 300}, kids(stack({"files", "markers"}),
                split(false, {0.7f, 0.3f}, kids(stack({"multitrack", "waveform"}), stack({"mixer"}))), split(false, {0.75f, 0.25f}, kids(stack({"effects_rack"}), stack({"audio_meters"})))));
        else if (name == "Mixing")
            w.root = split(false, {0.45f, 0.55f}, kids(stack({"multitrack"}), split(true, {1872, 48}, kids(stack({"mixer"}), stack({"audio_meters"})))));
        else if (name == "Restoration")
            w.root = split(false, {0.5f, 0.5f}, kids(stack({"waveform"}), split(true, {0.7f, 0.3f}, kids(stack({"spectral"}), stack({"effects_rack"})))));
    }
    if (!w.root) return makeError("unknown workspace '" + name + "' for app '" + app + "'");
    return w;
}

// ---------------------------------------------------------------- web panels
Result<PanelManifest> loadPanelManifest(const std::string& folder) {
    std::ifstream f(std::filesystem::path(folder) / "panel.json");
    if (!f) return makeError("panel.json not found in " + folder);
    std::stringstream ss;
    ss << f.rdbuf();
    auto j = Json::parse(ss.str());
    if (!j) return j.error();
    const Json& m = j.value();
    PanelManifest p;
    p.id = m.at("id").asString();
    p.name = m.at("name").asString();
    p.version = m.at("version").asString();
    p.main = m.at("main").asString().empty() ? "index.html" : m.at("main").asString();
    for (const auto& h : m.at("hosts").asArray()) p.hosts.push_back(h.asString());
    for (const auto& h : m.at("permissions").asArray()) p.permissions.push_back(h.asString());
    p.minWidth = static_cast<int>(m.at("minSize").at("width").asInt(240));
    p.minHeight = static_cast<int>(m.at("minSize").at("height").asInt(160));
    p.folder = folder;
    if (p.id.empty() || p.name.empty()) return makeError("panel.json needs 'id' and 'name'");
    if (!std::filesystem::exists(std::filesystem::path(folder) / p.main)) return makeError("panel main file missing: " + p.main);
    // Reject path traversal in the entry point.
    if (p.main.find("..") != std::string::npos) return makeError("invalid panel entry point");
    return p;
}

std::vector<PanelManifest> scanPanels(const std::string& root) {
    std::vector<PanelManifest> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(root, ec))
        if (e.is_directory())
            if (auto m = loadPanelManifest(e.path().string())) out.push_back(m.value());
    return out;
}

} // namespace qd::ws
