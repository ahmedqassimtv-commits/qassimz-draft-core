#include "qd/photo/Document.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {
namespace {

Error error(std::string m) { return Error{std::move(m)}; }

template <typename Layers, typename Fn>
bool walk(Layers& layers, Fn&& fn) {  // fn(layer, its list, index); true stops
    for (size_t i = 0; i < layers.size(); ++i) {
        if (fn(layers[i], layers, i)) return true;
        if (walk(layers[i].children, fn)) return true;
    }
    return false;
}

Rect coverOf(const Layer& l) {
    if (l.kind == Kind::Group) {
        Rect r;
        for (const Layer& c : l.children) r = unite(r, coverOf(c));
        return r;
    }
    if (!l.pixels) return {};
    Rect r = l.pixels->inked();
    if (!r.empty()) { r.x += l.x; r.y += l.y; }
    return r;
}

std::shared_ptr<Raster> ownPixels(Layer& l) {
    auto r = l.pixels ? std::make_shared<Raster>(*l.pixels) : std::make_shared<Raster>(4);
    l.pixels = r;
    return r;
}

Raster full(const Rect& r) {
    Raster g(1);
    constexpr uint8_t on = 255;
    g.fill(r, {&on, 1});
    return g;
}

// A layer is called what it says: the first line, cut between characters and not inside one.
std::string titleOf(const std::string& text) {
    std::string t = text.substr(0, text.find('\n'));
    size_t n = std::min<size_t>(t.size(), 60);
    while (n > 0 && n < t.size() && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
    t.resize(n);
    return t;
}

inline int halved(int v, int level) { return floorDiv(v, 1 << level); }

// ---- effects: the shape they follow, and whether the covers at hand were made from it

bool hasEffects(const Layer& l) { return l.effects && l.effects->active() && l.kind != Kind::Adjustment; }

void stampOf(const Layer& l, const Layer& from, std::vector<int64_t>& stamp, std::vector<std::shared_ptr<const Raster>>& keep) {
    const auto add = [&](auto v) { stamp.push_back(static_cast<int64_t>(v)); };
    const auto raster = [&](const std::shared_ptr<const Raster>& r) { add(reinterpret_cast<intptr_t>(r.get())); if (r) keep.push_back(r); };
    const auto real = [&](float v) { add(std::lround(v * 65536.0f)); };
    const bool group = from.kind == Kind::Group;
    raster(l.pixels);
    add(group ? l.x : 0); add(group ? l.y : 0);
    add(l.mask && l.mask->enabled);
    if (l.mask) { raster(l.mask->grey); add(l.mask->x - (group ? 0 : from.x)); add(l.mask->y - (group ? 0 : from.y)); real(l.mask->density); real(l.mask->feather); }
    add(l.outline && l.outline->enabled);
    if (l.outline) { raster(l.outline->grey); add(l.outline->x - (group ? 0 : from.x)); add(l.outline->y - (group ? 0 : from.y)); real(l.outline->density); real(l.outline->feather); }
    if (!group) return;
    for (const Layer& c : l.children) {
        add(c.visible); add(c.clipped); add(c.clipsTogether); add(static_cast<int>(c.blend)); real(c.opacity); real(c.fill);
        add(hasEffects(c));
        if (hasEffects(c)) for (const char ch : effectsJson(*c.effects).dump(0)) add(ch);
        stampOf(c, from, stamp, keep);
    }
}

// The layer's coverage with its mask, in its own coordinates (a group's: the document's). A group is flattened once,
// for the part that will be asked for.
ShapeReader shapeOf(const Layer& l, const Rect& needed) {
    const bool group = l.kind == Kind::Group;
    std::shared_ptr<const Raster> px = l.pixels;
    if (group) {
        auto flat = std::make_shared<Raster>(4);
        if (!needed.empty()) {
            std::vector<uint8_t> rgba(static_cast<size_t>(needed.w) * needed.h * 4);
            flatten(nodesOf(l.children), needed, rgba.data());
            flat->write(needed, rgba.data());
            flat->prune();
        }
        px = std::move(flat);
    }
    std::vector<LayerMask> masks;
    for (const auto* m : {&l.mask, &l.outline}) if (*m && (*m)->enabled) { masks.push_back(**m); if (!group) { masks.back().x -= l.x; masks.back().y -= l.y; } }
    return [px, masks](const Rect& r, uint8_t* grey) {
        std::vector<uint8_t> row(static_cast<size_t>(r.w) * 4), veil(static_cast<size_t>(r.w));
        for (int y = 0; y < r.h; ++y, grey += r.w) {
            if (!px || !px->readRow(r.x, r.y + y, r.w, row.data())) { std::fill_n(grey, r.w, uint8_t{0}); continue; }
            for (int x = 0; x < r.w; ++x) grey[x] = row[static_cast<size_t>(x) * 4 + 3];
            for (const LayerMask& mask : masks) {
                mask.seen()->readRow(r.x - mask.x, r.y + y - mask.y, r.w, veil.data());
                for (int x = 0; x < r.w; ++x) grey[x] = static_cast<uint8_t>(static_cast<float>(grey[x]) * (1 - mask.density + mask.density * static_cast<float>(veil[static_cast<size_t>(x)]) / 255) + 0.5f);
            }
        }
    };
}
Rect ownCover(const Layer& l) {  // what it covers, in the coordinates its effects are made in
    if (l.kind == Kind::Group) return coverOf(l);
    return l.pixels ? l.pixels->inked() : Rect{};
}
const EffectCovers& coversFor(const Layer& l) {
    std::vector<int64_t> stamp;
    std::vector<std::shared_ptr<const Raster>> keep;
    stampOf(l, l, stamp, keep);
    if (!l.covers || l.covers->effects != l.effects || l.covers->stamp != stamp) {
        const Rect inked = ownCover(l);
        l.covers = makeCovers(l.effects, shapeOf(l, inked), inked);
        l.covers->stamp = std::move(stamp);
        l.covers->keep = std::move(keep);
    }
    return *l.covers;
}
Rect grownBy(const Rect& r, int by) { return r.empty() ? r : Rect{r.x - by, r.y - by, r.w + 2 * by, r.h + 2 * by}; }
int reachOf(const Layer& l) { return hasEffects(l) ? static_cast<int>(std::ceil(l.effects->reach())) : 0; }

} // namespace

const Raster* LayerMask::seen() const {
    if (feather <= 0 || !grey) return grey.get();
    if (!soft || softOf != grey || softBy != feather) {
        soft = std::make_shared<const Raster>(feathered(*grey, feather));
        softOf = grey;
        softBy = feather;
    }
    return soft.get();
}

std::vector<Node> nodesOf(const std::vector<Layer>& layers, int level) {
    std::vector<Node> out;
    out.reserve(layers.size());
    for (const Layer& l : layers) {
        Node n;
        n.group = l.kind == Kind::Group;
        n.raster = l.pixels.get();
        n.at = {halved(l.x, level), halved(l.y, level), 0, 0};
        if (!l.shapes && l.pixels && hasEffects(l)) { const Rect r = l.pixels->inked(); n.at.w = halved(r.right(), level); n.at.h = halved(r.bottom(), level); }  // its rectangle is its shape then
        n.adjust = l.kind == Kind::Adjustment ? l.adjuster.get() : nullptr;
        // An empty layer is nothing, also when it is clipped: what it is clipped to stays as it was.
        n.visible = l.visible && !(l.clipped && l.kind == Kind::Pixel && l.pixels && l.pixels->tiles().empty());
        n.clipped = l.clipped;
        n.clipsBlendTogether = l.clipsTogether;
        n.knockout = l.knockout;
        n.shapes = l.shapes;
        n.blending = l.blending.get();
        n.background = l.background;
        n.opacity = l.opacity;
        n.fill = l.fill;
        n.blend = l.blend;
        for (const auto& [from, to] : {std::pair{&l.mask, &n.mask}, std::pair{&l.outline, &n.vectorMask}}) {
            if (!*from) continue;
            const LayerMask& m = **from;
            to->raster = m.seen();
            to->at = {halved(m.x, level), halved(m.y, level), 0, 0};
            to->outside = m.grey->outside();
            to->density = m.density;
            to->enabled = m.enabled;
        }
        if (n.group) n.children = nodesOf(l.children, level);
        if (l.visible && hasEffects(l)) {
            n.paints = paintsOf(coversFor(l), n.group ? Rect{} : Rect{halved(l.x, level), halved(l.y, level), 0, 0}, level);
            n.paintsAsGroup = l.effects->asGroup;
        }
        out.push_back(std::move(n));
    }
    return out;
}

Raster shapePixels(const ShapeSpec& s, const Affine& at) {
    using Type = ShapeSpec::Type;
    using Side = ShapeSpec::Side;
    constexpr Rect kFar{-40000, -40000, 80000, 80000};
    const bool open = s.type == Type::Line;
    const std::vector<Contour> shape = open ? std::vector<Contour>{{{0, 0}, {s.w, s.h}}} : s.type == Type::Path ? s.path : std::vector<Contour>{s.type == Type::Ellipse ? ellipse(0, 0, s.w, s.h) : rectangle(0, 0, s.w, s.h, s.radius)};
    const auto covered = [&](std::vector<Contour> cs, Rule rule) {
        for (Contour& k : cs)
            for (Point& p : k) p = at.at(p);
        return cover(cs, kFar, rule);
    };
    const Rule rule = s.type == Type::Path && s.evenOdd ? Rule::EvenOdd : Rule::NonZero;
    Raster out(4);
    const Raster body = open ? Raster(1) : covered(shape, rule);
    if (s.filled && !open) paintThrough(out, body, s.fill, {});
    if (s.strokeWidth <= 0) return out;
    const Side side = open ? Side::Center : s.side;
    std::vector<Contour> line;
    for (const Contour& c : shape) {
        auto part = outline(c, side == Side::Center ? s.strokeWidth : 2 * s.strokeWidth, !open);
        std::ranges::move(part, std::back_inserter(line));
    }
    Raster edge = covered(std::move(line), Rule::NonZero);
    if (side != Side::Center)
        edge.edit(edge.tiles(), [&](const Rect& part, uint8_t* p, int stride) {
            std::vector<uint8_t> row(static_cast<size_t>(part.w));
            for (int y = 0; y < part.h; ++y) {
                body.readRow(part.x, part.y + y, part.w, row.data());
                for (int x = 0; x < part.w; ++x) {
                    uint8_t& v = p[static_cast<size_t>(y) * stride + x];
                    const int keep = side == Side::Inside ? row[static_cast<size_t>(x)] : 255 - row[static_cast<size_t>(x)];
                    v = static_cast<uint8_t>((v * keep + 127) / 255);
                }
            }
        });
    paintThrough(out, edge, s.stroke, {});
    return out;
}

Document::Document(int width, int height) {
    m_now.width = std::clamp(width, 1, 300000);
    m_now.height = std::clamp(height, 1, 300000);
    m_history.push_back({"New", m_now});
    m_opened = m_now;
}

Document::Document(State state, std::string label) : m_now(std::move(state)) {
    LayerId top = 0;
    walk(m_now.layers, [&](Layer& l, auto&, size_t) {
        l.id = m_nextId++;
        if (l.kind != Kind::Group && l.visible) top = l.id;
        if (l.kind == Kind::Adjustment) l.adjuster = std::make_shared<Adjuster>(l.adjust);
        return false;
    });
    std::map<uint32_t, uint32_t> sources;  // copies go on sharing what they hold, under numbers of this document
    walk(m_now.layers, [&](Layer& l, auto&, size_t) {
        if (!l.smart) return false;
        const auto [it, first] = sources.try_emplace(l.smart->source, m_nextId);
        if (first) ++m_nextId;
        Smart one = *l.smart;
        one.source = it->second;
        l.smart = std::make_shared<const Smart>(std::move(one));
        return false;
    });
    if (top) m_now.selected = {top};
    m_history.push_back({std::move(label), m_now});
    m_opened = m_now;
}

// ---------------------------------------------------------------- the tree

const Layer* Document::find(LayerId id) const {
    const Layer* r = nullptr;
    if (id) walk(m_now.layers, [&](const Layer& l, auto&, size_t) { return l.id == id && (r = &l); });
    return r;
}
Layer* Document::findNow(LayerId id) { return const_cast<Layer*>(std::as_const(*this).find(id)); }
const Layer* Document::active() const { return m_now.selected.empty() ? nullptr : find(m_now.selected.back()); }
size_t Document::layerCount() const {
    size_t n = 0;
    walk(m_now.layers, [&](const Layer&, auto&, size_t) { ++n; return false; });
    return n;
}
Rect Document::bounds(LayerId id) const {
    const Layer* l = find(id);
    if (l && l->smart) {  // of what it holds: a filter that spreads does not move its middle
        const Rect in = l->smart->look->inked();
        if (in.empty()) return {};
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
        for (const auto& [x, y] : {std::pair{in.x, in.y}, std::pair{in.right(), in.y}, std::pair{in.x, in.bottom()}, std::pair{in.right(), in.bottom()}}) {
            const double px = l->at.a * x + l->at.c * y + l->at.e, py = l->at.b * x + l->at.d * y + l->at.f;
            x0 = std::min(x0, px); y0 = std::min(y0, py); x1 = std::max(x1, px); y1 = std::max(y1, py);
        }
        const int l0 = static_cast<int>(std::floor(x0 + 1e-6)), t0 = static_cast<int>(std::floor(y0 + 1e-6));
        return {l0, t0, static_cast<int>(std::ceil(x1 - 1e-6)) - l0, static_cast<int>(std::ceil(y1 - 1e-6)) - t0};
    }
    return l ? coverOf(*l) : Rect{};
}

LayerId Document::layerAt(Point p) const {
    const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
    const auto go = [&](const auto& self, const std::vector<Layer>& list) -> LayerId {
        for (size_t i = list.size(); i-- > 0;) {
            const Layer& l = list[i];
            if (!l.visible || l.opacity * l.fill <= 0) continue;
            if (l.mask && l.mask->enabled) {
                uint8_t g = 0;
                l.mask->grey->readRow(x - l.mask->x, y - l.mask->y, 1, &g);
                if (g < 26 && l.mask->density > 0.9f) continue;
            }
            if (l.kind == Kind::Group) {
                if (const LayerId in = self(self, l.children)) return in;
            } else if (l.pixels) {
                uint8_t px[4] = {};
                l.pixels->readRow(x - l.x, y - l.y, 1, px);
                if (px[3] > 25) return l.id;
            }
        }
        return 0;
    };
    return go(go, m_now.layers);
}

std::string Document::freeName(std::string_view stem) const {
    for (int n = 1;; ++n) {
        std::string name = std::string(stem) + " " + std::to_string(n);
        if (!walk(m_now.layers, [&](const Layer& l, auto&, size_t) { return l.name == name; })) return name;
    }
}

LayerId Document::add(Layer layer) {
    walk(layer.children, [&](Layer& l, auto&, size_t) { l.id = m_nextId++; return false; });
    const LayerId id = layer.id = m_nextId++;
    const LayerId near = m_now.selected.empty() ? 0 : m_now.selected.back();
    bool placed = false;
    if (near)
        placed = walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
            if (l.id != near) return false;
            if (l.kind == Kind::Group && l.open) l.children.push_back(std::move(layer));
            else {
                // Not between a layer and what is clipped to it, unless the new one is clipped too.
                size_t to = i + 1;
                while (!layer.clipped && !l.clipped && to < list.size() && list[to].clipped) ++to;
                list.insert(list.begin() + static_cast<std::ptrdiff_t>(to), std::move(layer));
            }
            return true;
        });
    if (!placed) m_now.layers.push_back(std::move(layer));
    m_now.selected = {id};
    m_now.onMask = false;
    touchAll();
    return id;
}

namespace {
Layer layerOf(std::string name, const Rect& r, const uint8_t* rgba) {
    Layer l;
    l.name = std::move(name);
    auto px = std::make_shared<Raster>(4);
    if (rgba && !r.empty()) {
        px->write({0, 0, r.w, r.h}, rgba);
        px->prune();
    }
    l.pixels = std::move(px);
    l.x = r.x;
    l.y = r.y;
    return l;
}
} // namespace

LayerId Document::addPixels(std::string name, const Rect& r, const uint8_t* rgba) {
    return add(layerOf(name.empty() ? freeName("Layer") : std::move(name), r, rgba));
}

LayerId Document::addOnto(LayerId on, std::string name, const Rect& r, const uint8_t* rgba) {
    const Layer* base = find(on);
    if (!base) return 0;
    const bool group = base->kind == Kind::Group, shaped = !group && base->kind != Kind::Adjustment && !bounds(on).empty();
    Layer l = layerOf(name.empty() ? freeName("Layer") : std::move(name), r, rgba);
    const LayerId id = l.id = m_nextId++;
    l.clipped = shaped;
    walk(m_now.layers, [&](Layer& k, std::vector<Layer>& list, size_t i) {
        if (k.id != on) return false;
        if (group) {
            k.children.push_back(std::move(l));
            k.open = true;
        } else {
            size_t to = i + 1;
            while (to < list.size() && list[to].clipped) ++to;  // over the pictures it already shows
            list.insert(list.begin() + static_cast<std::ptrdiff_t>(to), std::move(l));
        }
        return true;
    });
    m_now.selected = {id};
    m_now.onMask = false;
    touchAll();
    return id;
}

Result<void> Document::select(std::vector<LayerId> ids, bool onMask) {
    std::erase_if(ids, [&](LayerId id) { return !find(id); });
    if (ids.empty() && !m_now.layers.empty()) return error("no such layer");
    m_now.selected = std::move(ids);
    const Layer* a = active();
    m_now.onMask = onMask && a && a->mask;
    return {};
}

std::vector<LayerId> Document::tops() const {
    std::vector<LayerId> out;
    const std::function<void(const std::vector<Layer>&)> go = [&](const std::vector<Layer>& list) {
        for (const Layer& l : list) {
            if (std::ranges::find(m_now.selected, l.id) != m_now.selected.end()) out.push_back(l.id);
            else go(l.children);
        }
    };
    go(m_now.layers);
    return out;
}

Result<void> Document::remove() {
    const std::vector<LayerId> gone = tops();
    if (gone.empty()) return error("no layer is selected");
    size_t inside = 0;
    for (const LayerId id : gone) {
        const Layer* l = find(id);
        if (l->locked) return error("\"" + l->name + "\" is locked");
        inside += 1;
        walk(l->children, [&](const Layer&, auto&, size_t) { ++inside; return false; });
    }
    if (inside == layerCount()) return error("a document keeps at least one layer");
    LayerId next = 0;
    for (const LayerId id : gone)
        walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
            if (l.id != id) return false;
            next = i > 0 ? list[i - 1].id : i + 1 < list.size() ? list[i + 1].id : 0;
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        });
    if (!find(next)) next = m_now.layers.empty() ? 0 : m_now.layers.back().id;
    m_now.selected.clear();
    if (next) m_now.selected = {next};
    m_now.onMask = false;
    touchAll();
    return {};
}

Result<void> Document::duplicate() {
    const std::vector<LayerId> from = tops();
    if (from.empty()) return error("no layer is selected");
    std::vector<LayerId> made;
    for (const LayerId id : from)
        walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
            if (l.id != id) return false;
            Layer c = l;
            c.id = m_nextId++;
            c.name += " copy";
            walk(c.children, [&](Layer& k, auto&, size_t) { k.id = m_nextId++; return false; });
            made.push_back(c.id);
            list.insert(list.begin() + static_cast<std::ptrdiff_t>(i) + 1, std::move(c));
            return true;
        });
    m_now.selected = std::move(made);
    m_now.onMask = false;
    touchAll();
    return {};
}

LayerId Document::addGroup() {
    Layer g;
    g.kind = Kind::Group;
    g.blend = Blend::PassThrough;
    g.name = freeName("Group");
    return add(std::move(g));
}
Result<void> Document::group() {
    const std::vector<LayerId> in = tops();
    if (in.empty()) {
        addGroup();
        return {};
    }
    Layer g;
    g.kind = Kind::Group;
    g.blend = Blend::PassThrough;
    g.name = freeName("Group");
    g.id = m_nextId++;
    const LayerId id = g.id, top = in.back();
    // The group takes the place of the highest one; the marker keeps it while the others leave.
    walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
        if (l.id != top) return false;
        list.insert(list.begin() + static_cast<std::ptrdiff_t>(i) + 1, std::move(g));
        return true;
    });
    std::vector<Layer> taken;
    for (const LayerId k : in)
        walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
            if (l.id != k) return false;
            taken.push_back(std::move(l));
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        });
    findNow(id)->children = std::move(taken);
    m_now.selected = {id};
    m_now.onMask = false;
    touchAll();
    return {};
}

Result<void> Document::ungroup() {
    const Layer* a = active();
    if (!a || a->kind != Kind::Group) return error("the active layer is not a group");
    std::vector<LayerId> freed;
    walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
        if (l.id != a->id) return false;
        std::vector<Layer> in = std::move(l.children);
        for (const Layer& c : in) freed.push_back(c.id);
        const auto at = list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        list.insert(at, std::make_move_iterator(in.begin()), std::make_move_iterator(in.end()));
        return true;
    });
    if (freed.empty() && !m_now.layers.empty()) freed = {m_now.layers.back().id};
    m_now.selected = std::move(freed);
    m_now.onMask = false;
    touchAll();
    return {};
}

Result<void> Document::place(LayerId id, LayerId parent, int index) {
    const Layer* l = find(id);
    if (!l) return error("no such layer");
    if (parent) {
        const Layer* p = find(parent);
        if (!p || p->kind != Kind::Group) return error("a layer can only go inside a group");
        if (parent == id || walk(l->children, [&](const Layer& k, auto&, size_t) { return k.id == parent; })) return error("a group cannot go inside itself");
    }
    // `index` counts places as they are now: one that is above the layer in the same list slides down by one.
    Layer moved;
    walk(m_now.layers, [&](Layer& k, std::vector<Layer>& list, size_t i) {
        if (k.id != id) return false;
        const std::vector<Layer>& to = parent ? findNow(parent)->children : m_now.layers;
        if (&to == &list && index > static_cast<int>(i)) --index;
        moved = std::move(k);
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    });
    std::vector<Layer>& to = parent ? findNow(parent)->children : m_now.layers;
    to.insert(to.begin() + std::clamp(index, 0, static_cast<int>(to.size())), std::move(moved));
    touchAll();
    return {};
}

Result<void> Document::shift(int by) {
    const Layer* a = active();
    if (!a) return error("no layer is selected");
    const LayerId id = a->id;
    walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
        if (l.id != id) return false;
        const int to = std::clamp(static_cast<int>(i) + by, 0, static_cast<int>(list.size()) - 1);
        const auto from = list.begin() + static_cast<std::ptrdiff_t>(i), dest = list.begin() + to;
        if (dest > from) std::rotate(from, from + 1, dest + 1);
        else std::rotate(dest, from, from + 1);
        return true;
    });
    touchAll();
    return {};
}

Result<void> Document::change(LayerId id, const std::function<void(Layer&)>& fn) {
    Layer* l = findNow(id);
    if (!l) return error("no such layer");
    fn(*l);
    touchAll();
    return {};
}

Result<void> Document::mergeDown() {
    const Layer* a = active();
    if (!a) return error("no layer is selected");
    const LayerId id = a->id;
    std::string why;
    walk(m_now.layers, [&](Layer& l, std::vector<Layer>& list, size_t i) {
        if (l.id != id) return false;
        const bool group = l.kind == Kind::Group;
        if (!group && i == 0) { why = "there is no layer below to merge with"; return true; }
        if (!group && list[i - 1].kind != Kind::Pixel && list[i - 1].kind != Kind::Text && list[i - 1].kind != Kind::Shape && list[i - 1].kind != Kind::Smart) { why = "the layer below has no pixels to merge into"; return true; }
        if (!group && list[i - 1].locked) { why = "the layer below is locked"; return true; }
        const size_t first = group ? i : i - 1;
        std::vector<Layer> pair(list.begin() + static_cast<std::ptrdiff_t>(first), list.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        Layer out;
        out.id = pair.front().id;
        out.name = pair.front().name;
        out.clipped = pair.front().clipped;
        out.visible = true;
        // The lower layer's own mode and opacity stay settings of the result; its mask is applied.
        if (!group) {
            out.opacity = pair[0].opacity;
            out.fill = pair[0].fill;
            out.blend = pair[0].blend;
            pair[0].opacity = pair[0].fill = 1;
            pair[0].blend = Blend::Normal;
            pair[0].clipped = false;
            pair[0].visible = true;
        } else {
            pair[0].clipped = false;
        }
        if (!group && hasEffects(pair[0])) { pair[0].fill = out.fill; out.fill = 1; }  // its effects are not under its fill
        Rect box;
        for (const Layer& p : pair) box = unite(box, grownBy(coverOf(p), reachOf(p)));
        if (group) for (const Layer& c : pair[0].children) box = unite(box, grownBy(coverOf(c), reachOf(c)));
        auto px = std::make_shared<Raster>(4);
        if (!box.empty()) {
            std::vector<uint8_t> flat8(static_cast<size_t>(box.w) * box.h * 4);
            flatten(nodesOf(pair), box, flat8.data());
            px->write(box, flat8.data());
            px->prune();
        }
        out.pixels = std::move(px);
        list[first] = std::move(out);
        if (!group) list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        m_now.selected = {list[first].id};
        return true;
    });
    if (!why.empty()) return error(why);
    m_now.onMask = false;
    touchAll();
    return {};
}

Result<void> Document::flattenAll() {
    std::vector<uint8_t> px = flat(area());
    for (size_t i = 0; i < px.size(); i += 4) {  // what stays clear becomes white, as a flattened file has no holes
        const int a = px[i + 3];
        for (size_t c = 0; c < 3; ++c) px[i + c] = static_cast<uint8_t>((px[i + c] * a + 255 * (255 - a) + 127) / 255);
        px[i + 3] = 255;
    }
    m_now.layers.clear();
    m_now.selected.clear();
    addPixels("Background", area(), px.data());
    return {};
}

Result<void> Document::stampVisible() {
    const std::vector<uint8_t> px = flat(area());
    if (!m_now.layers.empty()) m_now.selected = {m_now.layers.back().id};
    if (const Layer* a = active(); a && a->kind == Kind::Group) m_now.selected.clear();
    addPixels({}, area(), px.data());
    return {};
}

Result<void> Document::rasterize() {
    bool any = false;
    for (const LayerId id : tops()) {
        Layer* l = findNow(id);
        if (l->kind != Kind::Text && l->kind != Kind::Shape && l->kind != Kind::Smart) continue;
        l->kind = Kind::Pixel;
        l->smart.reset();
        any = true;
    }
    return any ? Result<void>{} : error("the layer is already pixels");
}

void Document::moveLayer(Layer& l, const Affine& m) {
    const auto moved = [&](const Raster& from, int x, int y) {
        if (m_resample == Resample::Automatic || m.b != 0 || m.c != 0) return transformed(from, m * Affine::move(x, y));
        const Rect in = from.inked();
        return resized(from, x, y, m.a, m.d, m_resample, in.x + x <= 0 && in.y + y <= 0 && in.right() + x >= m_now.width && in.bottom() + y >= m_now.height);
    };
    const auto moveMask = [&](std::optional<LayerMask>& k) {
        if (!k || !k->linked) return;
        if (m.onlyMoves() && m.e == std::floor(m.e) && m.f == std::floor(m.f)) {
            k->x += static_cast<int>(m.e);
            k->y += static_cast<int>(m.f);
            return;
        }
        k->grey = std::make_shared<Raster>(moved(*k->grey, k->x, k->y));
        k->x = k->y = 0;
    };
    moveMask(l.mask);
    moveMask(l.outline);
    for (Layer& c : l.children) moveLayer(c, m);
    if (l.kind == Kind::Smart) {
        l.at = m * l.at;
        const bool whole = m.onlyMoves() && m.e == std::floor(m.e) && m.f == std::floor(m.f);
        if (l.smart->mask) {
            Smart s = *l.smart;
            if (whole) { s.maskX += static_cast<int>(m.e); s.maskY += static_cast<int>(m.f); }
            else { s.mask = std::make_shared<Raster>(moved(*s.mask, s.maskX, s.maskY)); s.maskX = s.maskY = 0; }
            l.smart = std::make_shared<const Smart>(std::move(s));
        }
        if (whole) {
            l.x += static_cast<int>(m.e);
            l.y += static_cast<int>(m.f);
        } else {  // while the hand turns it, it is seen without its filters
            const bool later = m_before.has_value() && !l.smart->filters.empty();
            (void)repaintSmart(l, !later);
            if (later) m_unfiltered.push_back(l.id);
        }
    } else if (l.kind == Kind::Text || l.kind == Kind::Shape) {
        l.at = m * l.at;
        if (m.onlyMoves() && m.e == std::floor(m.e) && m.f == std::floor(m.f)) {
            l.x += static_cast<int>(m.e);
            l.y += static_cast<int>(m.f);
        } else {
            (void)repaint(l);
        }
    } else if (l.pixels) {
        if (m.onlyMoves()) {
            l.x += static_cast<int>(std::lround(m.e));
            l.y += static_cast<int>(std::lround(m.f));
        } else {
            l.pixels = std::make_shared<Raster>(moved(*l.pixels, l.x, l.y));
            l.x = l.y = 0;
        }
    }
}
void Document::bendLayer(Layer& l, const Bend& b) {
    const auto through = [&](const Raster& px, int x, int y) {
        const Rect in = px.inked(), at{in.x + x, in.y + y, in.w, in.h};
        return in.empty() ? px : throughNet(px, x, y, netOf(at, b), round(at));
    };
    for (auto* k : {&l.mask, &l.outline})
        if (*k && (*k)->linked) { (*k)->grey = std::make_shared<Raster>(through(*(*k)->grey, (*k)->x, (*k)->y)); (*k)->x = (*k)->y = 0; }
    for (Layer& c : l.children) bendLayer(c, b);
    if (l.kind == Kind::Smart) {
        Smart s = *l.smart;
        s.bends.push_back({std::exchange(l.at, Affine{}), b});
        if (s.mask) { s.mask = std::make_shared<Raster>(through(*s.mask, s.maskX, s.maskY)); s.maskX = s.maskY = 0; }
        const bool later = m_before.has_value() && !s.filters.empty();
        l.smart = std::make_shared<const Smart>(std::move(s));
        (void)repaintSmart(l, !later);
        if (later) m_unfiltered.push_back(l.id);
    } else if (l.kind == Kind::Shape) {  // its outline is bent and not its pixels: it is a path from then on
        ShapeSpec& s = l.shape;
        std::vector<Contour> from = s.type == ShapeSpec::Type::Path ? s.path : s.type == ShapeSpec::Type::Line ? std::vector<Contour>{outline({{0, 0}, {s.w, s.h}}, std::max(1.0f, s.strokeWidth), false)} : std::vector<Contour>{s.type == ShapeSpec::Type::Ellipse ? ellipse(0, 0, s.w, s.h) : rectangle(0, 0, s.w, s.h, s.radius)};
        if (s.type == ShapeSpec::Type::Line) { s.fill = s.stroke; s.filled = true; s.strokeWidth = 0; }
        for (Contour& c : from) {
            Contour fine;
            for (size_t i = 0; i < c.size(); ++i) {  // a straight side may come out round
                const Point p = l.at.at(c[i]), q = l.at.at(c[(i + 1) % c.size()]);
                const int n = std::clamp(static_cast<int>(std::ceil(std::hypot(q.x - p.x, q.y - p.y) / 4)), 1, 500);
                for (int k = 0; k < n; ++k) {
                    const float t = static_cast<float>(k) / static_cast<float>(n);
                    const Spot o = b({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t});
                    fine.push_back({static_cast<float>(o.x), static_cast<float>(o.y)});
                }
            }
            c = std::move(fine);
        }
        s.type = ShapeSpec::Type::Path;
        s.path = std::move(from);
        l.at = Affine{};
        (void)repaint(l);
    } else if (l.pixels) {
        l.pixels = std::make_shared<const Raster>(through(*l.pixels, l.x, l.y));
        l.x = l.y = 0;
    }
}
void Document::transformAll(std::vector<Layer>& layers, const Affine& m) {
    for (Layer& l : layers) moveLayer(l, m);
}

Result<void> Document::nudge(int dx, int dy) {
    const std::vector<LayerId> ids = tops();
    if (ids.empty()) return error("no layer is selected");
    for (const LayerId id : ids)
        if (find(id)->locked) return error("\"" + find(id)->name + "\" is locked");
    for (const LayerId id : ids) moveLayer(*findNow(id), Affine::move(dx, dy));
    touchAll();
    return {};
}

Result<void> Document::addMask(MaskFrom from) {
    const Layer* a = active();
    if (!a) return error("no layer is selected");
    if (a->mask) return error("the layer already has a mask");
    if (from == MaskFrom::Selection && !m_now.selection) from = MaskFrom::White;
    LayerMask m;
    if (from == MaskFrom::NotSelection) {
        if (!m_now.selection) return error("nothing is selected");
        // Grey that is white outside: hidden where it was selected, and seen past the picture's edge too.
        const Rect r = m_now.selection->tiles();
        std::vector<uint8_t> g = m_now.selection->read(r);
        for (uint8_t& v : g) v = static_cast<uint8_t>(255 - v);
        Raster rest(1, 255);
        rest.write(r, g.data());
        m.grey = std::make_shared<const Raster>(std::move(rest));
    } else if (from == MaskFrom::Transparency) {
        if (a->kind != Kind::Pixel || !a->pixels) return error("select a layer of pixels");
        const Rect r = a->pixels->inked();
        if (r.empty()) return error("there is nothing on this layer yet");
        Layer& l = *findNow(a->id);
        auto grey = std::make_shared<Raster>(1);
        const auto px = ownPixels(l);
        px->edit(r, [&](const Rect& part, uint8_t* p, int stride) {
            std::vector<uint8_t> row(static_cast<size_t>(part.w));
            for (int y = 0; y < part.h; ++y) {
                uint8_t* o = p + static_cast<size_t>(y) * stride + 3;
                for (size_t x = 0; x < row.size(); ++x, o += 4) { row[x] = *o; if (*o) *o = 255; }
                grey->write({part.x, part.y + y, part.w, 1}, row.data());
            }
        });
        grey->prune();
        m.grey = std::move(grey);
        m.x = l.x;
        m.y = l.y;
    } else {
        m.grey = from == MaskFrom::Selection ? std::make_shared<const Raster>(*m_now.selection) : std::make_shared<const Raster>(1, from == MaskFrom::White ? uint8_t{255} : uint8_t{0});
    }
    findNow(a->id)->mask = std::move(m);
    if (from == MaskFrom::Selection || from == MaskFrom::NotSelection) setSelection(std::nullopt);
    m_now.onMask = true;
    touchAll();
    return {};
}

Result<void> Document::removeMask(bool apply) {
    const Layer* a = active();
    if (!a || !a->mask) return error("the layer has no mask");
    Layer& l = *findNow(a->id);
    if (apply) {
        if (l.kind != Kind::Pixel) return error("only a layer of pixels can take its mask in");
        const LayerMask m = *l.mask;
        const auto px = ownPixels(l);
        const Rect r = px->inked();
        px->edit(r, [&](const Rect& part, uint8_t* p, int stride) {
            std::vector<uint8_t> g(static_cast<size_t>(part.w));
            for (int y = 0; y < part.h; ++y) {
                m.grey->readRow(part.x + l.x - m.x, part.y + y + l.y - m.y, part.w, g.data());
                uint8_t* o = p + static_cast<size_t>(y) * stride + 3;
                for (int x = 0; x < part.w; ++x, o += 4) *o = static_cast<uint8_t>(static_cast<float>(*o) * (1 - m.density * (1 - g[static_cast<size_t>(x)] / 255.0f)) + 0.5f);
            }
        });
        px->prune();
    }
    l.mask.reset();
    m_now.onMask = false;
    touchAll();
    return {};
}

Result<void> Document::setEffects(LayerId id, Effects effects) {
    const Layer* l = find(id);
    if (!l) return error("no such layer");
    if (l->locked) return error("\"" + l->name + "\" is locked");
    if (l->kind == Kind::Adjustment) return error("an adjustment layer has no shape for effects to follow");
    return change(id, [&](Layer& k) { k.effects = effects.list.empty() ? nullptr : std::make_shared<const Effects>(std::move(effects)); });
}
Result<void> Document::bakeEffects() {
    const Layer* a = active();
    if (!a || !a->effects) return error("the layer has no effects");
    if (a->locked) return error("\"" + a->name + "\" is locked");
    if (a->kind == Kind::Group) return error("merge the group to make its effects pixels");
    Layer one = *a;
    one.opacity = 1;
    one.blend = Blend::Normal;
    one.clipped = false;
    one.visible = true;
    const Rect box = grownBy(coverOf(one), reachOf(one));
    auto px = std::make_shared<Raster>(4);
    if (!box.empty()) {
        std::vector<uint8_t> rgba(static_cast<size_t>(box.w) * box.h * 4);
        const std::vector<Layer> alone{one};
        flatten(nodesOf(alone), box, rgba.data());
        px->write(box, rgba.data());
        px->prune();
    }
    return change(a->id, [&](Layer& l) {
        l.kind = Kind::Pixel;
        l.smart.reset();
        l.pixels = std::move(px);
        l.x = l.y = 0;
        l.fill = 1;
        l.mask.reset();
        l.effects.reset();
        l.covers.reset();
    });
}

LayerId Document::addAdjustment(std::string_view type) {
    const AdjustType* t = adjustmentType(type);
    if (!t) return 0;
    Layer l;
    l.kind = Kind::Adjustment;
    l.name = freeName(t->label);
    l.adjust.type = type;
    if (t->extra == AdjustType::Extra::Curve) l.adjust.points = {{0, 0}, {255, 255}};
    if (t->extra == AdjustType::Extra::OneColour) l.adjust.light = {236, 138, 0};
    l.adjuster = std::make_shared<Adjuster>(l.adjust);
    LayerMask m;
    m.grey = m_now.selection ? std::make_shared<const Raster>(*m_now.selection) : std::make_shared<const Raster>(1, uint8_t{255});
    l.mask = std::move(m);
    if (m_now.selection) setSelection(std::nullopt);
    return add(std::move(l));
}

Result<void> Document::setAdjustment(LayerId id, Adjustment a) {
    Layer* l = findNow(id);
    if (!l || l->kind != Kind::Adjustment) return error("the layer is not an adjustment");
    if (!adjustmentType(a.type)) return error("unknown adjustment \"" + a.type + "\"");
    std::ranges::sort(a.points);
    l->adjuster = std::make_shared<Adjuster>(a);
    l->adjust = std::move(a);
    touchAll();
    return {};
}

Result<void> Document::repaint(Layer& l) {
    if (l.kind == Kind::Shape) {
        l.pixels = std::make_shared<Raster>(shapePixels(l.shape, l.at));
        l.x = l.y = 0;
        return {};
    }
    if (l.kind == Kind::Smart) return repaintSmart(l);
    if (l.kind != Kind::Text) return {};
    if (!m_text) return error("this build cannot draw text");
    // Drawn at the size it will be seen, then only turned and placed.
    const double scale = std::clamp(std::sqrt(std::fabs(l.at.det())), 0.01, 100.0);
    auto r = m_text(l.text, static_cast<float>(scale));
    if (!r) return r.error();
    const Affine rest = l.at * Affine::scale(1 / scale, 1 / scale);
    if (std::fabs(rest.a - 1) < 1e-6 && std::fabs(rest.b) < 1e-6 && std::fabs(rest.c) < 1e-6 && std::fabs(rest.d - 1) < 1e-6) {
        l.pixels = std::make_shared<Raster>(std::move(*r));
        l.x = static_cast<int>(std::lround(rest.e));
        l.y = static_cast<int>(std::lround(rest.f));
    } else {
        l.pixels = std::make_shared<Raster>(transformed(*r, rest));
        l.x = l.y = 0;
    }
    return {};
}

Result<void> Document::setText(LayerId id, const TextSpec& spec) {
    Layer* l = findNow(id);
    if (!l || l->kind != Kind::Text) return error("the layer is not text");
    Layer next = *l;
    next.text = spec;
    if (auto r = repaint(next); !r) return r;
    if (l->name == titleOf(l->text.text) && !spec.text.empty()) next.name = titleOf(spec.text);
    *l = std::move(next);
    touchAll();
    return {};
}
Result<void> Document::setShape(LayerId id, const ShapeSpec& spec) {
    Layer* l = findNow(id);
    if (!l || l->kind != Kind::Shape) return error("the layer is not a shape");
    l->shape = spec;
    touchAll();
    return repaint(*l);
}
Result<TextSet> Document::textPlaces(LayerId id) const {
    const Layer* l = find(id);
    if (!l || l->kind != Kind::Text) return error("the layer is not text");
    if (!m_set) return error("this build cannot set text");
    return m_set(l->text, 1, false);
}
Result<void> Document::textToShape() {
    const Layer* a = active();
    if (!a || a->kind != Kind::Text) return error("the layer is not text");
    if (a->locked) return error("\"" + a->name + "\" is locked");
    if (!m_set) return error("this build cannot set text");
    auto set = m_set(a->text, 1, true);
    if (!set) return set.error();
    if (set->shapes.empty()) return error("there is nothing written yet");
    Layer& l = *findNow(a->id);
    l.kind = Kind::Shape;
    l.shape = {};
    l.shape.type = ShapeSpec::Type::Path;
    l.shape.fill = set->shapes.front().colour;  // one shape has one colour: the first letter's
    float r = 0, b = 0;
    for (const TextShape& s : set->shapes) for (const Contour& c : s.contours) { for (const Point& p : c) { r = std::max(r, p.x); b = std::max(b, p.y); } l.shape.path.push_back(c); }
    l.shape.w = r;
    l.shape.h = b;
    l.text = {};
    touchAll();
    return repaint(l);
}
Result<LayerId> Document::addText(const TextSpec& spec, Point at, bool onBaseline) {
    if (onBaseline && m_set && !spec.vertical) if (auto set = m_set(spec, 1, false); set.ok() && !set->lines.empty()) at.y -= set->lines.front().baseline;
    Layer l;
    l.kind = Kind::Text;
    l.name = spec.text.empty() ? freeName("Text") : titleOf(spec.text);
    l.text = spec;
    l.at = Affine::move(std::round(at.x), std::round(at.y));
    if (auto r = repaint(l); !r) return r.error();
    return add(std::move(l));
}
Result<LayerId> Document::addShape(const ShapeSpec& spec, Point at) {
    Layer l;
    l.kind = Kind::Shape;
    l.name = freeName(spec.type == ShapeSpec::Type::Ellipse ? "Ellipse" : spec.type == ShapeSpec::Type::Line ? "Line" : spec.type == ShapeSpec::Type::Path ? "Shape" : "Rectangle");
    l.shape = spec;
    l.at = Affine::move(at.x, at.y);
    if (auto r = repaint(l); !r) return r.error();
    return add(std::move(l));
}

// ---------------------------------------------------------------- the selection

Rect Document::selectionBox() const { return m_now.selection ? m_now.selection->inked() : Rect{}; }

void Document::setSelection(std::optional<Raster> grey, Combine how, float feather) {
    const auto old = m_now.selection;
    if (grey && feather > 0) grey = softened(*grey, area(), feather);
    if (grey && old && how != Combine::New) {
        Raster out = *old;
        const Rect r = unite(old->tiles(), grey->tiles());
        out.edit(r, [&](const Rect& part, uint8_t* p, int stride) {
            std::vector<uint8_t> row(static_cast<size_t>(part.w));
            for (int y = 0; y < part.h; ++y) {
                grey->readRow(part.x, part.y + y, part.w, row.data());
                uint8_t* o = p + static_cast<size_t>(y) * stride;
                for (int x = 0; x < part.w; ++x) {
                    const uint8_t n = row[static_cast<size_t>(x)];
                    o[x] = how == Combine::Add ? std::max(o[x], n) : how == Combine::Subtract ? std::min<uint8_t>(o[x], static_cast<uint8_t>(255 - n)) : std::min(o[x], n);
                }
            }
        });
        grey = std::move(out);
    } else if (grey && how == Combine::Subtract) {
        grey.reset();
    }
    if (grey) {
        // Only what is inside the picture can be selected.
        Raster kept(1);
        const Rect in = intersect(grey->inked(), area());
        if (!in.empty()) kept.write(in, grey->read(in).data());
        kept.prune();
        if (kept.empty()) m_now.selection.reset();
        else m_now.selection = std::make_shared<const Raster>(std::move(kept));
    } else {
        m_now.selection.reset();
    }
    if (old && !m_now.selection) m_lastSelection = old;
}

void Document::invertSelection() {
    Raster all = full(area());
    if (m_now.selection) {
        const auto old = m_now.selection;
        all.edit(intersect(old->tiles(), area()), [&](const Rect& part, uint8_t* p, int stride) {
            std::vector<uint8_t> row(static_cast<size_t>(part.w));
            for (int y = 0; y < part.h; ++y) {
                old->readRow(part.x, part.y + y, part.w, row.data());
                for (int x = 0; x < part.w; ++x) p[static_cast<size_t>(y) * stride + x] = static_cast<uint8_t>(255 - row[static_cast<size_t>(x)]);
            }
        });
    }
    setSelection(std::move(all));
}

Result<void> Document::reselect() {
    if (!m_lastSelection) return error("there is no earlier selection");
    m_now.selection = m_lastSelection;
    return {};
}

Result<void> Document::modifySelection(std::string_view how, float amount) {
    if (!m_now.selection) return error("nothing is selected");
    amount = std::clamp(amount, 0.1f, 1000.0f);
    if (how == "feather") {
        setSelection(softened(*m_now.selection, area(), amount));
        return {};
    }
    if (how != "expand" && how != "contract" && how != "smooth" && how != "border") return error("unknown selection change");
    if (how == "smooth") {
        Raster s = softened(*m_now.selection, area(), amount / 2);
        s.edit(s.tiles(), [](const Rect& part, uint8_t* p, int stride) {
            for (int y = 0; y < part.h; ++y)
                for (int x = 0; x < part.w; ++x) {
                    uint8_t& v = p[static_cast<size_t>(y) * stride + x];
                    v = static_cast<uint8_t>(std::clamp((v - 128) * 6 + 128, 0, 255));
                }
        });
        setSelection(std::move(s));
        return {};
    }
    // The distance to the edge, by two sweeps over the picture (exact enough below a pixel for round corners).
    const int pad = static_cast<int>(std::ceil(amount)) + 2;
    const Rect in = selectionBox(), r{in.x - pad, in.y - pad, in.w + 2 * pad, in.h + 2 * pad};
    const std::vector<uint8_t> g = m_now.selection->read(r);
    const auto distance = [&](bool toInside) {
        constexpr float kFar = 1e9f, kDiagonal = 1.41421356f;
        std::vector<float> d(g.size());
        for (size_t i = 0; i < d.size(); ++i) {
            const float v = g[i] / 255.0f, in01 = toInside ? v : 1 - v;
            d[i] = in01 >= 0.5f ? 0 : in01 > 0 ? 0.5f - in01 : kFar;
        }
        const auto w = static_cast<size_t>(r.w);
        const auto relax = [&](size_t i, size_t j, float c) { d[i] = std::min(d[i], d[j] + c); };
        for (int y = 0; y < r.h; ++y)
            for (int x = 0; x < r.w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + static_cast<size_t>(x);
                if (x) relax(i, i - 1, 1);
                if (y) relax(i, i - w, 1);
                if (x && y) relax(i, i - w - 1, kDiagonal);
                if (y && x + 1 < r.w) relax(i, i - w + 1, kDiagonal);
            }
        for (int y = r.h - 1; y >= 0; --y)
            for (int x = r.w - 1; x >= 0; --x) {
                const size_t i = static_cast<size_t>(y) * w + static_cast<size_t>(x);
                if (x + 1 < r.w) relax(i, i + 1, 1);
                if (y + 1 < r.h) relax(i, i + w, 1);
                if (x + 1 < r.w && y + 1 < r.h) relax(i, i + w + 1, kDiagonal);
                if (y + 1 < r.h && x) relax(i, i + w - 1, kDiagonal);
            }
        return d;
    };
    std::vector<uint8_t> out(g.size());
    const auto grade = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
    if (how == "expand") {
        const auto d = distance(true);
        for (size_t i = 0; i < out.size(); ++i) out[i] = grade(amount + 1 - d[i]);  // the first pixel outside is 1 away, so 3 takes in three
    } else if (how == "contract") {
        const auto d = distance(false);
        for (size_t i = 0; i < out.size(); ++i) out[i] = grade(d[i] - amount);
    } else {
        const auto a = distance(true), b = distance(false);
        for (size_t i = 0; i < out.size(); ++i) out[i] = grade(amount / 2 + 0.5f - std::max(a[i], b[i]));
    }
    Raster next(1);
    next.write(r, out.data());
    setSelection(std::move(next));
    return m_now.selection ? Result<void>{} : error("nothing is left selected");
}

Result<void> Document::selectFromLayer(LayerId id) {
    const Layer* l = find(id);
    if (!l) return error("no such layer");
    const Rect r = intersect(coverOf(*l), area());
    if (r.empty()) return error("the layer is empty");
    Layer alone = *l;
    alone.visible = true;
    alone.clipped = false;
    alone.opacity = alone.fill = 1;
    alone.blend = Blend::Normal;
    std::vector<uint8_t> px(static_cast<size_t>(r.w) * r.h * 4), a(static_cast<size_t>(r.w) * r.h);
    const std::vector<Layer> one{std::move(alone)};
    flatten(nodesOf(one), r, px.data());
    for (size_t i = 0; i < a.size(); ++i) a[i] = px[i * 4 + 3];
    Raster g(1);
    g.write(r, a.data());
    setSelection(std::move(g));
    return {};
}

Result<void> Document::selectSimilar(Point at, int tolerance, bool contiguous, bool allLayers, Combine how) {
    const Layer* a = active();
    if (!allLayers && (!a || !a->pixels)) return error("the active layer has no pixels");
    const Rect r = area();
    std::vector<uint8_t> px;
    if (allLayers) px = flat(r);
    else px = a->pixels->read({r.x - a->x, r.y - a->y, r.w, r.h});
    setSelection(similar(px, r, at, tolerance, contiguous), how);
    return {};
}

// ---------------------------------------------------------------- pixels

struct Document::Target {
    Layer* layer;
    std::shared_ptr<Raster> raster;
    Limits limits;
    bool mask;
};

Result<Document::Target> Document::target() {
    const Layer* a = active();
    if (!a) return error("no layer is selected");
    Layer& l = *findNow(a->id);
    if (l.locked) return error("\"" + l.name + "\" is locked");
    if (!l.visible) return error("\"" + l.name + "\" is hidden");
    Target t{&l, nullptr, {m_now.selection, l.x, l.y, l.lockAlpha}, false};
    if (l.mask && (m_now.onMask || l.kind == Kind::Adjustment)) {
        auto g = std::make_shared<Raster>(*l.mask->grey);
        l.mask->grey = g;
        t.raster = std::move(g);
        t.limits = {m_now.selection, l.mask->x, l.mask->y, false};
        t.mask = true;
        return t;
    }
    switch (l.kind) {
        case Kind::Group: return error("pick a layer inside the group first");
        case Kind::Adjustment: return error("this adjustment has no mask to paint on");
        case Kind::Text: return error("this layer is still text: rasterize it to paint on it");
        case Kind::Shape: return error("this layer is still a shape: rasterize it to paint on it");
        case Kind::Smart: return error("this layer is a smart object: edit its contents, or rasterize it to paint on it");
        case Kind::Pixel: break;
    }
    t.raster = ownPixels(l);
    return t;
}

Result<void> Document::fillWith(Colour colour, bool keepClear) {
    auto t = target();
    if (!t) return t.error();
    if (keepClear && !t->mask) t->limits.lockAlpha = true;
    const Raster all = m_now.selection ? *m_now.selection : full(area());
    t->limits.selection.reset();
    paintThrough(*t->raster, all, colour, t->limits);
    touchAll();
    return {};
}
Result<void> Document::clearPixels() {
    if (!m_now.selection && !m_now.onMask) return remove();
    auto t = target();
    if (!t) return t.error();
    const Raster all = m_now.selection ? *m_now.selection : full(area());
    t->limits.selection.reset();
    paintThrough(*t->raster, all, {}, t->limits, true);
    t->raster->prune();
    touchAll();
    return {};
}
Result<void> Document::bucket(Point at, int tolerance, bool contiguous, Colour colour) {
    const std::vector<uint8_t> px = flat(area());
    auto t = target();
    if (!t) return t.error();
    paintThrough(*t->raster, similar(px, area(), at, tolerance, contiguous), colour, t->limits);
    touchAll();
    return {};
}
Result<void> Document::eraseLike(Point at, int tolerance, bool contiguous, bool allLayers, float opacity) {
    auto t = target();
    if (!t) return t.error();
    if (t->mask) return error("choose the layer itself, not its mask");
    const Rect all = area();
    std::vector<uint8_t> px = allLayers ? flat(all) : t->raster->read({all.x - t->limits.dx, all.y - t->limits.dy, all.w, all.h});
    paintThrough(*t->raster, similar(px, all, at, tolerance, contiguous), {0, 0, 0, static_cast<uint8_t>(std::lround(std::clamp(opacity, 0.0f, 1.0f) * 255))}, t->limits, true);
    touchAll();
    return {};
}
Result<void> Document::patch(int byX, int byY, bool there) {
    if (!m_now.selection) return error("select what is to be mended first");
    if (!byX && !byY) return {};
    auto t = target();
    if (!t) return t.error();
    if (t->mask) return error("choose the layer itself, not its mask");
    const Rect r = selectionBox();
    const Raster chosen = *m_now.selection;
    const std::vector<uint8_t> cover = chosen.read(r);
    if (there) mend(*t->raster, {r.x - t->limits.dx + byX, r.y - t->limits.dy + byY, r.w, r.h}, cover, -byX, -byY);
    else mend(*t->raster, {r.x - t->limits.dx, r.y - t->limits.dy, r.w, r.h}, cover, byX, byY);
    touchAll();
    return {};
}
Result<void> Document::fillLike() {
    if (!m_now.selection) return error("select what is to go first");
    auto t = target();
    if (!t) return t.error();
    if (t->mask) return error("choose the layer itself, not its mask");
    const Rect r = selectionBox();
    if (!remade(*t->raster, {r.x - t->limits.dx, r.y - t->limits.dy, r.w, r.h}, m_now.selection->read(r), t->raster->inked())) return error("there is not enough round it to fill it from");
    touchAll();
    return {};
}
Result<void> Document::mendEyes(Point at, float pupil, float darken) {
    auto t = target();
    if (!t) return t.error();
    if (t->mask) return error("choose the layer itself, not its mask");
    // The red that hangs together with what was pressed, within reach of an eye.
    const int reach = std::max(12, static_cast<int>(static_cast<float>(std::max(m_now.width, m_now.height)) * (0.02f + 0.06f * std::clamp(pupil, 0.0f, 1.0f))));
    const int cx = static_cast<int>(std::floor(at.x)), cy = static_cast<int>(std::floor(at.y));
    const Rect r{cx - reach, cy - reach, 2 * reach + 1, 2 * reach + 1}, mine{r.x - t->limits.dx, r.y - t->limits.dy, r.w, r.h};
    std::vector<uint8_t> px = t->raster->read(mine);
    const auto red = [&](int x, int y) { const uint8_t* p = px.data() + (static_cast<size_t>(y) * r.w + x) * 4; const float other = static_cast<float>(std::max(p[1], p[2])); return p[3] ? std::clamp((static_cast<float>(p[0]) - other * 1.35f - 12) / 40, 0.0f, 1.0f) : 0.0f; };
    std::vector<uint8_t> in(static_cast<size_t>(r.w) * r.h);
    std::vector<std::array<int, 2>> todo;
    for (int d = 0; d <= reach / 2 && todo.empty(); ++d)  // the nearest red to the press
        for (int j = -d; j <= d && todo.empty(); ++j) for (int i = -d; i <= d && todo.empty(); ++i) if (red(reach + i, reach + j) > 0.4f) todo.push_back({reach + i, reach + j});
    if (todo.empty()) return error("there is no red eye here");
    in[static_cast<size_t>(todo[0][1]) * r.w + todo[0][0]] = 1;
    while (!todo.empty()) {
        const auto [x, y] = todo.back();
        todo.pop_back();
        for (const auto& [i, j] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            const int qx = x + i, qy = y + j;
            if (qx < 0 || qy < 0 || qx >= r.w || qy >= r.h || std::hypot(qx - reach, qy - reach) > reach) continue;
            uint8_t& seen = in[static_cast<size_t>(qy) * r.w + qx];
            if (seen || red(qx, qy) <= 0.05f) continue;
            seen = 1;
            todo.push_back({qx, qy});
        }
    }
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            if (!in[static_cast<size_t>(y) * r.w + x]) continue;
            const float k = red(x, y);
            uint8_t* p = px.data() + (static_cast<size_t>(y) * r.w + x) * 4;
            const float grey = static_cast<float>(std::min(p[1], p[2])) * (1 - 0.7f * std::clamp(darken, 0.0f, 1.0f));
            for (int c = 0; c < 3; ++c) p[c] = static_cast<uint8_t>(std::lround(p[c] + (grey - p[c]) * k));
        }
    t->raster->write(mine, px.data());
    touchAll();
    return {};
}
Result<void> Document::historySource(int snapshot, int step) {
    if (snapshot == 0) m_source.reset();
    else if (snapshot > 0 && static_cast<size_t>(snapshot) <= m_shots.size()) m_source = m_shots[static_cast<size_t>(snapshot) - 1].state;
    else if (step >= 0 && static_cast<size_t>(step) < m_history.size()) m_source = m_history[static_cast<size_t>(step)].state;
    else return error("there is no such point in the history");
    m_sourceAt = {snapshot >= 0 ? snapshot : -1, snapshot >= 0 ? -1 : step};
    return {};
}
Result<void> Document::drawGradient(GradientKind kind, Point from, Point to, Colour a, Colour b) {
    auto t = target();
    if (!t) return t.error();
    gradient(*t->raster, m_now.selection ? selectionBox() : area(), kind, from, to, a, b, t->limits);
    touchAll();
    return {};
}
Result<void> Document::applyAdjustment(const Adjustment& a) {
    auto t = target();
    if (!t) return t.error();
    if (t->mask && a.type != "invert") return error("choose the layer itself, not its mask");
    if (!t->mask) {
        if (a.type != "brightness" || a.value("legacy") < 0.5) return recolour(Adjuster(a));
        Adjustment from = a;  // the old contrast spreads from how light the picture is
        if (const auto counted = histogram(); counted.ok()) {
            double sum = 0, all = 0;
            for (size_t c = 0; c < 3; ++c)
                for (size_t v = 0; v < 256; ++v) { const double n = static_cast<double>(counted.value()[c][v]) * (c == 0 ? 0.3 : c == 1 ? 0.59 : 0.11); sum += n * static_cast<double>(v); all += n; }
            if (all > 0) from.middle = static_cast<float>(std::round(sum / all) / 255);
        }
        return recolour(Adjuster(from));
    }
    const Rect r = area();
    // Outside the picture the mask turns too, so moving the layer later shows no seam.
    const Rect mine{r.x - t->limits.dx, r.y - t->limits.dy, r.w, r.h};
    t->raster->edit(mine, [&](const Rect& part, uint8_t* p, int stride) {
        std::vector<uint8_t> sel(static_cast<size_t>(part.w), 255);
        for (int y = 0; y < part.h; ++y) {
            if (m_now.selection) m_now.selection->readRow(part.x + t->limits.dx, part.y + y + t->limits.dy, part.w, sel.data());
            for (int x = 0; x < part.w; ++x) {
                uint8_t& v = p[static_cast<size_t>(y) * stride + x];
                v = static_cast<uint8_t>((v * (255 - sel[static_cast<size_t>(x)]) + (255 - v) * sel[static_cast<size_t>(x)] + 127) / 255);
            }
        }
    });
    touchAll();
    return {};
}
Result<void> Document::recolour(const Adjuster& run) {
    auto t = target();
    if (!t) return t.error();
    if (t->mask) return error("choose the layer itself, not its mask");
    t->raster->edit(t->raster->inked(), [&](const Rect& part, uint8_t* p, int stride) {
        std::vector<uint8_t> row(static_cast<size_t>(part.w) * 4), sel(static_cast<size_t>(part.w), 255);
        for (int y = 0; y < part.h; ++y) {
            uint8_t* o = p + static_cast<size_t>(y) * stride;
            std::copy_n(o, row.size(), row.begin());
            run.apply(row);
            if (m_now.selection) m_now.selection->readRow(part.x + t->limits.dx, part.y + y + t->limits.dy, part.w, sel.data());
            for (size_t i = 0; i < row.size(); ++i) {
                const int k = sel[i / 4];
                o[i] = static_cast<uint8_t>((o[i] * (255 - k) + row[i] * k + 127) / 255);
            }
        }
    });
    touchAll();
    return {};
}

namespace {
// Where a filter runs: what the layer covers and a little around it, inside the selection.
Rect filterArea(const Raster& on, const Limits& l, bool mask, const Rect& page, const Raster* selection, float reach) {
    const int pad = static_cast<int>(std::ceil(reach * 3));
    Rect r = mask ? page : on.inked();
    if (r.empty()) return {};
    if (!mask) r = {r.x + l.dx - pad, r.y + l.dy - pad, r.w + 2 * pad, r.h + 2 * pad};
    return selection ? intersect(r, selection->inked()) : r;
}
} // namespace

Result<Document::Target> Document::source() {
    if (!onSmart()) return target();
    Layer& l = *findNow(active()->id);
    if (l.locked) return error("\"" + l.name + "\" is locked");
    if (!l.visible) return error("\"" + l.name + "\" is hidden");
    Target t{&l, std::make_shared<Raster>(*l.pixels), {m_now.selection, l.x, l.y, false}, false};
    if (m_stage < 0 || m_stage >= static_cast<int>(l.smart->filters.size())) return t;
    Layer under = l;  // as it is under that filter, and not through the mask of them all
    Smart s = *l.smart;
    s.filters.resize(static_cast<size_t>(m_stage));
    s.mask.reset();
    under.smart = std::make_shared<const Smart>(std::move(s));
    if (auto r = repaintSmart(under); !r) return r.error();
    t.raster = std::make_shared<Raster>(*under.pixels);
    t.limits.dx = under.x;
    t.limits.dy = under.y;
    return t;
}
Result<void> Document::applyFilter(const Filter& f) { return applyFilters({&f, 1}); }
Result<void> Document::applyFilters(std::span<const Filter> all) {
    auto t = target();
    if (!t) return t.error();
    auto r = filterBox(*t, all);
    if (!r) return r.error();
    putFiltered(*t, r.value(), filtered(*t, all, r.value(), r.value()));
    return {};
}
Result<Rect> Document::filterBox(const Target& t, std::span<const Filter> all) const {
    if (all.empty()) return error("no filter was chosen");
    int reach = 0;
    bool page = false;
    for (const Filter& f : all) {
        const FilterType* type = filterType(f.type);
        if (!type) return error("unknown filter \"" + f.type + "\"");
        page = page || type->page;
        reach += filterReach(f);
    }
    const Rect ink = inkOf(t);
    if (ink.empty() && !page) return error("there is nothing on this layer yet");
    Rect r = page ? area() : intersect({ink.x - reach, ink.y - reach, ink.w + 2 * reach, ink.h + 2 * reach}, unite(area(), ink));
    if (m_now.selection) r = page ? selectionBox() : intersect(r, selectionBox());
    if (r.empty()) return error("the selection holds nothing of this layer");
    return r;
}
Rect Document::inkOf(const Target& t) const {
    if (t.mask) return area();
    Rect ink = t.raster->inked();
    if (!ink.empty()) { ink.x += t.limits.dx; ink.y += t.limits.dy; }
    return ink;
}
// One after the other, the first on the layer as it is. Each reads as far round what is wanted as those after it look.
std::vector<uint8_t> Document::filtered(const Target& t, std::span<const Filter> all, const Rect& whole, const Rect& part) const {
    const int dx = t.limits.dx, dy = t.limits.dy;
    // The page and what the layer has beyond it: past that a filter meets the pixels at the edge again, so the side of a
    // photograph does not fade or darken.
    const Rect most = unite(area(), inkOf(t));
    const auto grown = [&](size_t from) {
        int reach = 0;
        for (const Filter& f : all.subspan(from)) reach += filterReach(f);
        return reach ? intersect({part.x - reach, part.y - reach, part.w + 2 * reach, part.h + 2 * reach}, most) : part;
    };
    Rect have = grown(0);
    std::vector<uint8_t> px = t.raster->read({have.x - dx, have.y - dy, have.w, have.h});
    if (t.mask) {
        std::vector<uint8_t> grey(px.size() * 4, 255);
        for (size_t i = 0; i < px.size(); ++i) grey[i * 4] = grey[i * 4 + 1] = grey[i * 4 + 2] = px[i];
        px = std::move(grey);
    }
    for (size_t i = 0; i < all.size(); ++i) {
        Filter f = all[i];
        f.page = whole;
        const Rect to = grown(i + 1);
        std::vector<uint8_t> out(static_cast<size_t>(to.w) * to.h * 4);
        const Helper* card = helper();
        if (!card || !card->filter || !card->filter(f, {have, px}, to, out)) runFilter(f, {have, px}, to, out);
        px = std::move(out);
        have = to;
    }
    return px;
}
Result<Rect> Document::galleryArea() {
    auto t = source();
    if (!t) return t.error();
    const Rect r = inkOf(*t);
    if (r.empty()) return error("there is nothing on this layer yet");
    return m_now.selection ? intersect(r, selectionBox()) : r;
}
Result<std::vector<uint8_t>> Document::galleryLook(std::span<const Filter> all, const Rect& part) {
    auto t = source();
    if (!t) return t.error();
    if (all.empty()) return filtered(*t, all, part, part);
    auto r = filterBox(*t, all);
    if (!r) return r.error();
    return filtered(*t, all, r.value(), part);
}
void Document::putFiltered(Target& t, const Rect& r, const std::vector<uint8_t>& out) {
    const int dx = t.limits.dx, dy = t.limits.dy;
    std::vector<uint8_t> sel;
    if (m_now.selection) sel = m_now.selection->read(r);
    t.raster->edit({r.x - dx, r.y - dy, r.w, r.h}, [&](const Rect& part, uint8_t* p, int stride) {
        for (int y = 0; y < part.h; ++y) {
            const size_t row = static_cast<size_t>(part.y + dy - r.y + y) * r.w + (part.x + dx - r.x);
            uint8_t* o = p + static_cast<size_t>(y) * stride;
            for (size_t x = 0; x < static_cast<size_t>(part.w); ++x) {
                const uint8_t* n = out.data() + (row + x) * 4;
                const float k = sel.empty() ? 1.0f : sel[row + x] / 255.0f;
                if (k <= 0) continue;
                const auto mix = [&](float a, float b) { return static_cast<uint8_t>(std::clamp(a + (b - a) * k, 0.0f, 255.0f) + 0.5f); };
                if (t.mask) { o[x] = mix(o[x], 0.299f * n[0] + 0.587f * n[1] + 0.114f * n[2]); continue; }
                uint8_t* q = o + x * 4;
                if (t.limits.lockAlpha) {
                    if (q[3] && n[3]) for (size_t c = 0; c < 3; ++c) q[c] = mix(q[c], n[c]);
                    continue;
                }
                // Mixed as they cover, so a colour never comes out of clear pixels.
                const float a = q[3] * (1 - k), b = n[3] * k, cover = a + b;
                if (cover > 0) for (size_t c = 0; c < 3; ++c) q[c] = static_cast<uint8_t>(std::clamp((q[c] * a + n[c] * b) / cover, 0.0f, 255.0f) + 0.5f);
                q[3] = static_cast<uint8_t>(std::clamp(cover, 0.0f, 255.0f) + 0.5f);
            }
        }
    });
    t.raster->prune();
    touchAll();
}
Result<RawSource> Document::rawSource() {
    auto t = source();
    if (!t) return t.error();
    if (t->mask) return error("choose the picture of the layer, not its mask");
    Rect ink = t->raster->inked();
    if (ink.empty()) return error("there is nothing on this layer yet");
    return RawSource(t->raster->read(ink), {ink.x + t->limits.dx, ink.y + t->limits.dy, ink.w, ink.h});
}
Result<void> Document::applyRaw(const Raw& raw) {
    auto from = rawSource();
    if (!from) return from.error();
    auto t = target();
    if (!t) return t.error();
    Rect r = from->area();
    if (m_now.selection) r = intersect(r, selectionBox());
    if (r.empty()) return error("the selection holds nothing of this layer");
    RawFixed fixed;
    putFiltered(*t, r, develop(raw, fixed.of(raw, *from), {static_cast<double>(r.x), static_cast<double>(r.y), 1, r.w, r.h}));
    return {};
}
Result<void> Document::applyLiquify(std::span<const LiquidStroke> strokes) {
    auto from = rawSource();
    if (!from) return from.error();
    auto t = target();
    if (!t) return t.error();
    LiquidNet net(from->area());
    bool pin = true;
    for (const LiquidStroke& s : strokes) { net.play(s); if (!s.points.empty()) pin = s.pin; }
    if (net.plain()) return error("nothing was changed");
    Rect r = from->area();
    if (m_now.selection) r = intersect(r, selectionBox());
    if (r.empty()) return error("the selection holds nothing of this layer");
    putFiltered(*t, r, liquified(net, *from, {static_cast<double>(r.x), static_cast<double>(r.y), 1, r.w, r.h}, pin));
    return {};
}
Result<Document::Whole> Document::wholeLayer() {
    auto t = target();
    if (!t) return t.error();
    if (t->mask) return error("choose the picture of the layer, not its mask");
    if (t->raster->inked().empty()) return error("there is nothing on this layer yet");
    const Rect a = area();
    Whole w{a.w, a.h, t->raster->read({a.x - t->limits.dx, a.y - t->limits.dy, a.w, a.h}), {}, a};
    if (m_now.selection) {
        w.selection = m_now.selection->read(a);
        w.may = intersect(a, selectionBox());
        if (w.may.empty()) return error("the selection holds nothing of this layer");
    }
    return w;
}
Result<void> Document::applyWhole(const std::vector<uint8_t>& rgba, const Rect& may) {
    auto t = target();
    if (!t) return t.error();
    const Rect a = area(), r = intersect(a, may);
    if (t->mask || r.empty() || rgba.size() != static_cast<size_t>(a.w) * a.h * 4) return error("the picture is not the one the plug-in was given");
    std::vector<uint8_t> part(static_cast<size_t>(r.w) * r.h * 4);
    for (int y = 0; y < r.h; ++y) std::copy_n(rgba.data() + (static_cast<size_t>(r.y - a.y + y) * a.w + (r.x - a.x)) * 4, static_cast<size_t>(r.w) * 4, part.data() + static_cast<size_t>(y) * r.w * 4);
    putFiltered(*t, r, part);
    return {};
}
Result<void> Document::applySharpen(float radius, float amount) {
    auto t = target();
    if (!t) return t.error();
    radius = std::clamp(radius, 0.1f, 250.0f);
    sharpen(*t->raster, filterArea(*t->raster, t->limits, t->mask, area(), m_now.selection.get(), 0), radius, std::clamp(amount, 0.0f, 5.0f), t->limits);
    touchAll();
    return {};
}

Result<std::vector<uint8_t>> Document::copyPixels(bool merged, Rect& box) const {
    const Layer* a = active();
    if (!merged && (!a || !a->pixels)) return error("the active layer has no pixels");
    box = merged ? area() : bounds(a->id);
    if (m_now.selection) box = intersect(box, selectionBox());
    if (box.empty()) return error(m_now.selection ? "the selection holds nothing of this layer" : "there is nothing on this layer yet");
    std::vector<uint8_t> px = merged ? flat(box) : a->pixels->read({box.x - a->x, box.y - a->y, box.w, box.h});
    if (m_now.selection) {
        const std::vector<uint8_t> sel = m_now.selection->read(box);
        for (size_t i = 0; i < sel.size(); ++i) px[i * 4 + 3] = static_cast<uint8_t>((px[i * 4 + 3] * sel[i] + 127) / 255);
    }
    return px;
}

Result<void> Document::liftSelection(bool cut) {
    if (!m_now.selection) return cut ? Result<void>(error("nothing is selected")) : duplicate();
    const Layer* a = active();
    if (cut && a && a->locked) return error("\"" + a->name + "\" is locked");
    if (cut && a && a->kind != Kind::Pixel) return error("rasterize the layer before cutting from it");
    Rect box;
    auto px = copyPixels(false, box);
    if (!px) return px.error();
    if (cut) {
        const bool onMask = std::exchange(m_now.onMask, false);
        if (auto r = clearPixels(); !r) { m_now.onMask = onMask; return r; }
    }
    addPixels({}, box, px->data());
    setSelection(std::nullopt);
    return {};
}

Result<void> Document::strokeBegin(Ink ink, const Brush& brush, Colour colour, Point at, const Pen& pen, Point cloneFrom) {
    if (m_stroke) return error("a stroke is already being made");
    auto t = target();
    if (!t) return t.error();
    if (t->mask && ink != Ink::Paint && ink != Ink::Erase && ink != Ink::Blur) return error("choose the layer itself, not its mask");
    std::shared_ptr<const Raster> was;
    int dx = 0, dy = 0;
    if (ink == Ink::History) {
        const State& from = m_source ? *m_source : m_opened;
        const Layer* then = nullptr;
        const auto look = [&](const auto& self, const std::vector<Layer>& in) -> void { for (const Layer& l : in) { if (l.id == t->layer->id) then = &l; self(self, l.children); } };
        look(look, from.layers);
        if (!then || !then->pixels) return error("this layer was not in the picture at that point of its history");
        was = then->pixels;
        dx = t->layer->x - then->x;
        dy = t->layer->y - then->y;
    }
    if (ink == Ink::Pattern && !patternOf(brush.pattern)) return error("choose a pattern first");
    m_stroke = std::make_unique<Stroke>(t->raster, ink, brush, colour, t->limits, cloneFrom);
    if (was) m_stroke->before(std::move(was), dx, dy);
    m_strokeBox = {};
    strokeTo(at, pen);
    return {};
}
void Document::strokeTo(Point at, const Pen& pen) { if (m_stroke) strokeGrew(m_stroke->to(at, pen)); }
void Document::strokeHold() { if (m_stroke) strokeGrew(m_stroke->hold()); }
void Document::strokeGrew(const Rect& r) {
    m_strokeBox = unite(m_strokeBox, r);
    // The layer's pixels changed in place: its effects follow where they did, and then those of the groups it is in.
    if (!r.empty() && !m_now.selected.empty()) {
        const std::vector<Layer*> chain = chainTo(m_now.selected.back());
        Rect changed = r;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            Layer& l = **it;
            if (!hasEffects(l)) continue;
            const int reach = reachOf(l);
            if (l.covers) {
                if (l.covers.use_count() > 1) l.covers = std::make_shared<EffectCovers>(*l.covers);  // the history keeps the old ones
                const Rect local = l.kind == Kind::Group ? changed : Rect{changed.x - l.x, changed.y - l.y, changed.w, changed.h};
                // What paint covers is known without looking through the whole layer; only a gradient needs the exact box.
                const bool exact = std::ranges::any_of(l.effects->list, [](const Effect& e) { return e.type == Effect::Type::GradientOverlay || e.useGradient; });
                remakeCovers(*l.covers, shapeOf(l, grownBy(local, 2 * reach + Raster::kTile)), local, exact ? ownCover(l) : unite(l.covers->shape, local));
            }
            changed = grownBy(changed, reach);
        }
    }
    touch(r);
}
bool Document::strokeEnd() {
    if (!m_stroke) return false;
    strokeGrew(m_stroke->finish());
    m_stroke.reset();
    return !m_strokeBox.empty();
}

// ---------------------------------------------------------------- moving pixels

Rect Document::round(const Rect& r) const {
    const Rect page{-2 * m_now.width - 2000, -2 * m_now.height - 2000, 5 * m_now.width + 4000, 5 * m_now.height + 4000};
    return unite(page, r);
}
namespace {
// What the selection holds of a picture, or what it leaves of it.
Raster partOf(const Raster& px, int dx, int dy, const Raster& selection, const Rect& box, bool held) {
    Raster out(4);
    if (!held) out = dx == 0 && dy == 0 ? px : transformed(px, Affine::move(dx, dy));
    if (held) {
        std::vector<uint8_t> all = px.read({box.x - dx, box.y - dy, box.w, box.h});
        const std::vector<uint8_t> sel = selection.read(box);
        for (size_t i = 0; i < sel.size(); ++i) { all[i * 4 + 3] = static_cast<uint8_t>((all[i * 4 + 3] * sel[i] + 127) / 255); if (!all[i * 4 + 3]) all[i * 4] = all[i * 4 + 1] = all[i * 4 + 2] = 0; }
        out.write(box, all.data());
    } else {
        out.edit(box, [&](const Rect& part, uint8_t* p, int stride) {
            std::vector<uint8_t> sel(static_cast<size_t>(part.w));
            for (int y = 0; y < part.h; ++y) {
                selection.readRow(part.x, part.y + y, part.w, sel.data());
                uint8_t* o = p + static_cast<size_t>(y) * static_cast<size_t>(stride) + 3;
                for (const uint8_t s : sel) { *o = static_cast<uint8_t>(*o - (*o * s + 127) / 255); o += 4; }
            }
        });
    }
    out.prune();
    return out;
}
void layOver(Raster& on, const Raster& top) {
    const Rect r = top.inked();
    if (r.empty()) return;
    on.edit(r, [&](const Rect& part, uint8_t* p, int stride) {
        std::vector<uint8_t> row(static_cast<size_t>(part.w) * 4);
        for (int y = 0; y < part.h; ++y) {
            if (!top.readRow(part.x, part.y + y, part.w, row.data())) continue;
            uint8_t* o = p + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (size_t x = 0; x < static_cast<size_t>(part.w); ++x, o += 4) {
                const int a = row[x * 4 + 3], under = o[3] * (255 - a), all = a * 255 + under;
                if (a == 0) continue;
                for (size_t c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>((row[x * 4 + c] * a * 255 + o[c] * under + all / 2) / all);
                o[3] = static_cast<uint8_t>((all + 127) / 255);
            }
        }
    });
}
}  // namespace

Result<void> Document::transformBegin(Moves what) {
    if (m_before) return error("a transform is already open");
    m_moves = what;
    m_part.reset();
    if (what == Moves::Selection) {
        if (!m_now.selection) return error("nothing is selected");
        m_moving = m_now.selection->inked();
        if (m_moving.empty()) return error("nothing is selected");
        m_before = m_now;
        return {};
    }
    const std::vector<LayerId> ids = tops();
    if (ids.empty()) return error("no layer is selected");
    Rect r;
    for (const LayerId id : ids) {
        if (find(id)->locked) return error("\"" + find(id)->name + "\" is locked");
        r = unite(r, bounds(id));
    }
    if (r.empty()) return error("there is nothing on this layer yet");
    if (const Layer* a = find(ids.front()); m_now.selection && ids.size() == 1 && a->kind == Kind::Pixel && a->pixels) {
        r = intersect(r, m_now.selection->inked());
        if (r.empty()) return error("the selection holds nothing of this layer");
        Part p{a->id, partOf(*a->pixels, a->x, a->y, *m_now.selection, r, true), what == Moves::Copy ? transformed(*a->pixels, Affine::move(a->x, a->y)) : partOf(*a->pixels, a->x, a->y, *m_now.selection, r, false)};
        r = p.cut.inked();
        if (r.empty()) return error("the selection holds nothing of this layer");
        m_part = std::move(p);
    }
    m_moving = r;
    m_before = m_now;
    return {};
}
Result<void> Document::movePart(const std::function<Raster(const Raster&, int, int)>& moved) {
    if (m_part) {
        Layer& l = *findNow(m_part->id);
        auto px = std::make_shared<Raster>(m_part->rest);
        layOver(*px, moved(m_part->cut, 0, 0));
        l.pixels = std::move(px);
        l.x = l.y = 0;
    }
    if (m_before->selection) m_now.selection = std::make_shared<const Raster>(moved(*m_before->selection, 0, 0));
    touchAll();
    return {};
}
Result<void> Document::transformBend(const Bend& given) {
    if (!m_before) return error("no transform is open");
    Bend b = given;
    if (!(b.w > 0) || !(b.h > 0)) { b.x = m_moving.x; b.y = m_moving.y; b.w = m_moving.w; b.h = m_moving.h; }
    if (const auto m = b.plain()) return transformTo(*m);
    const std::function<Result<void>(const Layer&)> may = [&](const Layer& l) -> Result<void> {
        if (l.kind == Kind::Text) return error("text is only turned, sized and slanted: make it a shape or a smart object first, or use Warp Text");
        if (l.kind == Kind::Smart && l.smart->bends.size() >= 8) return error("this smart object was bent too many times: convert it to a smart object again");
        for (const Layer& c : l.children) if (auto r = may(c); !r) return r;
        return {};
    };
    if (m_moves != Moves::Selection) for (const LayerId id : tops()) if (auto r = may(*find(id)); !r) return r;
    m_now.layers = m_before->layers;
    m_now.selection = m_before->selection;
    m_unfiltered.clear();
    if (m_part || m_moves == Moves::Selection) return movePart([&](const Raster& px, int, int) { const Rect in = px.inked(); return in.empty() ? px : throughNet(px, 0, 0, netOf(in, b), round(in)); });
    for (const LayerId id : tops()) bendLayer(*findNow(id), b);
    touchAll();
    return {};
}
Result<void> Document::transformTo(const Affine& m) {
    if (!m_before) return error("no transform is open");
    if (std::fabs(m.det()) < 1e-9) return error("the size cannot be zero");
    m_now.layers = m_before->layers;
    m_now.selection = m_before->selection;
    if (m_part || m_moves == Moves::Selection) {
        if (m == Affine{}) { touchAll(); return {}; }
        const Affine whole = m.onlyMoves() ? Affine::move(std::round(m.e), std::round(m.f)) : m;
        return movePart([&](const Raster& px, int, int) { return transformed(px, whole); });
    }
    m_unfiltered.clear();
    for (const LayerId id : tops()) moveLayer(*findNow(id), m);
    touchAll();
    return {};
}
void Document::transformEnd(bool keep) {
    if (!m_before) return;
    if (!keep) {
        m_now = std::move(*m_before);
        touchAll();
    } else if (!m_unfiltered.empty()) {
        for (const LayerId id : m_unfiltered) if (Layer* l = findNow(id)) (void)repaintSmart(*l);
        touchAll();
    }
    m_unfiltered.clear();
    m_before.reset();
    m_part.reset();
}

// The pixels of the active layer, or what is selected of them, through a net that is made for them.
Result<void> Document::throughOwnNet(const std::function<Result<Net>(const Raster&, int, int)>& make) {
    auto t = target();
    if (!t) return t.error();
    if (t->mask) return error("choose the picture of the layer, not its mask");
    Layer& l = *t->layer;
    const Rect ink = l.pixels->inked();
    if (ink.empty()) return error("there is nothing on this layer yet");
    const auto bends = [&](const Raster& px, int dx, int dy) -> Result<Raster> {
        auto net = make(px, dx, dy);
        if (!net) return net.error();
        const Rect in = px.inked();
        Raster out = throughNet(px, dx, dy, finer(*net, 4), round({in.x + dx, in.y + dy, in.w, in.h}));
        m_net = std::make_shared<const Net>(std::move(*net));
        return out;
    };
    if (!m_now.selection) {
        auto out = bends(*l.pixels, l.x, l.y);
        if (!out) return out.error();
        l.pixels = std::make_shared<const Raster>(std::move(*out));
    } else {
        const Rect r = intersect({ink.x + l.x, ink.y + l.y, ink.w, ink.h}, m_now.selection->inked());
        if (r.empty()) return error("the selection holds nothing of this layer");
        const Raster cut = partOf(*l.pixels, l.x, l.y, *m_now.selection, r, true);
        auto out = bends(cut, 0, 0);
        if (!out) return out.error();
        auto px = std::make_shared<Raster>(partOf(*l.pixels, l.x, l.y, *m_now.selection, r, false));
        layOver(*px, *out);
        l.pixels = std::move(px);
    }
    l.x = l.y = 0;
    touchAll();
    return {};
}
Result<void> Document::applyPuppet(const Puppet& p) {
    return throughOwnNet([&](const Raster& px, int dx, int dy) { return puppetNet(px, dx, dy, p); });
}
Result<void> Document::applyPlanes(std::span<const Slab> planes) {
    return throughOwnNet([&](const Raster& px, int dx, int dy) { const Rect in = px.inked(); return planesNet({in.x + dx, in.y + dy, in.w, in.h}, planes); });
}

// ---------------------------------------------------------------- the whole picture

Result<void> Document::crop(Rect r, bool deleteOutside, std::optional<Colour> fill) {
    if (r.w < 1 || r.h < 1) return error("the crop is empty");
    const Rect was{-r.x, -r.y, m_now.width, m_now.height};  // the page there was, on the new one
    transformAll(m_now.layers, Affine::move(-r.x, -r.y));
    // A mask that is not linked still belongs to the picture's place.
    walk(m_now.layers, [&](Layer& l, auto&, size_t) {
        if (l.mask && !l.mask->linked) { l.mask->x -= r.x; l.mask->y -= r.y; }
        return false;
    });
    for (Guide& g : m_now.guides) g.at -= static_cast<float>(g.vertical ? r.x : r.y);
    m_now.width = r.w;
    m_now.height = r.h;
    if (deleteOutside)
        walk(m_now.layers, [&](Layer& l, auto&, size_t) {
            if (l.kind != Kind::Pixel || !l.pixels) return false;
            const Rect keep{-l.x, -l.y, r.w, r.h}, in = intersect(l.pixels->inked(), keep);
            if (in == l.pixels->inked()) return false;
            auto px = std::make_shared<Raster>(4);
            if (!in.empty()) px->write(in, l.pixels->read(in).data());
            l.pixels = std::move(px);
            return false;
        });
    if (fill && !m_now.layers.empty() && m_now.layers.front().kind == Kind::Pixel) {
        Layer& l = m_now.layers.front();
        auto px = l.pixels ? std::make_shared<Raster>(*l.pixels) : std::make_shared<Raster>(4);
        const Rect page{0, 0, r.w, r.h};
        const int top = std::clamp(was.y, 0, r.h), bottom = std::clamp(was.bottom(), top, r.h), left = std::clamp(was.x, 0, r.w), right = std::clamp(was.right(), left, r.w);
        for (const Rect& part : {Rect{0, 0, r.w, top}, Rect{0, bottom, r.w, r.h - bottom}, Rect{0, top, left, bottom - top}, Rect{right, top, r.w - right, bottom - top}})
            if (const Rect q = intersect(page, part); !q.empty()) px->fill({q.x - l.x, q.y - l.y, q.w, q.h}, *fill);
        l.pixels = std::move(px);
    }
    m_now.selection.reset();
    touchAll();
    return {};
}
Result<void> Document::resizeCanvas(int w, int h, float ax, float ay, std::optional<Colour> fill) {
    if (w < 1 || h < 1 || w > 300000 || h > 300000) return error("the size must be 1 to 300000 pixels");
    const int dx = static_cast<int>(std::lround(static_cast<float>(m_now.width - w) * ax)), dy = static_cast<int>(std::lround(static_cast<float>(m_now.height - h) * ay));
    return crop({dx, dy, w, h}, false, fill);
}
namespace {
void unlinkedMasksToo(std::vector<Layer>& layers, std::vector<LayerId>& ids) {
    walk(layers, [&](Layer& l, auto&, size_t) {
        if (l.mask && !l.mask->linked) { l.mask->linked = true; ids.push_back(l.id); }
        return false;
    });
}
} // namespace
Result<void> Document::resizeImage(int w, int h, Resample how, bool scaleEffects) {
    if (w < 1 || h < 1 || w > 300000 || h > 300000) return error("the size must be 1 to 300000 pixels");
    std::vector<LayerId> unlinked;
    unlinkedMasksToo(m_now.layers, unlinked);
    m_resample = how;
    transformAll(m_now.layers, Affine::scale(double(w) / m_now.width, double(h) / m_now.height));
    m_resample = Resample::Automatic;
    for (const LayerId id : unlinked) findNow(id)->mask->linked = false;
    // A shadow stays as large beside its layer as it was.
    const float by = static_cast<float>(std::sqrt(double(w) / m_now.width * h / m_now.height));
    if (scaleEffects) walk(m_now.layers, [&](Layer& l, auto&, size_t) {
        if (!l.effects) return false;
        Effects fx = *l.effects;
        for (Effect& e : fx.list) { e.size = std::min(250.0f, e.size * by); e.distance = std::min(30000.0f, e.distance * by); e.soften = std::min(16.0f, e.soften * by); }
        l.effects = std::make_shared<const Effects>(std::move(fx));
        return false;
    });
    for (Guide& g : m_now.guides) g.at *= g.vertical ? static_cast<float>(w) / static_cast<float>(m_now.width) : static_cast<float>(h) / static_cast<float>(m_now.height);
    m_now.width = w;
    m_now.height = h;
    m_now.selection.reset();
    touchAll();
    return {};
}
Result<void> Document::turn(int quarters) {
    quarters = ((quarters % 4) + 4) % 4;
    if (!quarters) return {};
    const double w = m_now.width, h = m_now.height;
    const Affine m = quarters == 1 ? Affine{0, 1, -1, 0, h, 0} : quarters == 2 ? Affine{-1, 0, 0, -1, w, h} : Affine{0, -1, 1, 0, 0, w};
    std::vector<LayerId> unlinked;
    unlinkedMasksToo(m_now.layers, unlinked);
    transformAll(m_now.layers, m);
    for (const LayerId id : unlinked) findNow(id)->mask->linked = false;
    for (Guide& g : m_now.guides) {
        // Clockwise the left edge becomes the top one, and what was the top is at the right.
        const float side = static_cast<float>(g.vertical ? w : h);
        if (quarters == 2 || g.vertical == (quarters == 3)) g.at = side - g.at;
        if (quarters != 2) g.vertical = !g.vertical;
    }
    if (quarters != 2) std::swap(m_now.width, m_now.height);
    m_now.selection.reset();
    touchAll();
    return {};
}
Result<void> Document::flip(bool horizontal) {
    std::vector<LayerId> unlinked;
    unlinkedMasksToo(m_now.layers, unlinked);
    for (Guide& g : m_now.guides) if (g.vertical == horizontal) g.at = static_cast<float>(horizontal ? m_now.width : m_now.height) - g.at;
    transformAll(m_now.layers, horizontal ? Affine{-1, 0, 0, 1, double(m_now.width), 0} : Affine{1, 0, 0, -1, 0, double(m_now.height)});
    for (const LayerId id : unlinked) findNow(id)->mask->linked = false;
    m_now.selection.reset();
    touchAll();
    return {};
}

// ---------------------------------------------------------------- guides

Result<void> Document::addGuide(Guide g) {
    if (!std::isfinite(g.at) || std::fabs(g.at) > 300000) return error("the guide would be nowhere near the picture");
    if (m_now.guides.size() >= kGuides) return error("there are 1000 guides already");
    m_now.guides.push_back(g);
    return {};
}
Result<void> Document::moveGuide(size_t index, float at) {
    if (index >= m_now.guides.size()) return error("no such guide");
    if (!std::isfinite(at) || std::fabs(at) > 300000) return error("the guide would be nowhere near the picture");
    m_now.guides[index].at = at;
    return {};
}
Result<void> Document::removeGuide(size_t index) {
    if (index >= m_now.guides.size()) return error("no such guide");
    m_now.guides.erase(m_now.guides.begin() + static_cast<std::ptrdiff_t>(index));
    return {};
}
Result<void> Document::layOutGuides(const GuideLayout& g) {
    const auto w = static_cast<float>(m_now.width), h = static_cast<float>(m_now.height);
    for (const float v : {g.gutterX, g.gutterY, g.left, g.top, g.right, g.bottom}) if (!std::isfinite(v) || v < 0) return error("a distance is less than nothing");
    if (g.columns < 0 || g.rows < 0 || g.columns > 200 || g.rows > 200) return error("0 to 200 columns and rows");
    const float left = g.margins ? g.left : 0, right = w - (g.margins ? g.right : 0), top = g.margins ? g.top : 0, bottom = h - (g.margins ? g.bottom : 0);
    std::vector<Guide> made;
    const auto once = [&](bool vertical, float at) { if (std::ranges::find(made, Guide{vertical, at}) == made.end()) made.push_back({vertical, at}); };
    if (g.margins) { once(true, left); once(true, right); once(false, top); once(false, bottom); }
    // What the columns share is what the gutters leave.
    const auto split = [&](bool vertical, int n, float gutter, float from, float to) {
        if (n < 1) return true;
        const float each = (to - from - gutter * static_cast<float>(n - 1)) / static_cast<float>(n);
        if (each <= 0) return false;
        for (int i = 0; i < n; ++i) { const float at = from + static_cast<float>(i) * (each + gutter); once(vertical, at); once(vertical, at + each); }
        return true;
    };
    if (left >= right || top >= bottom || !split(true, g.columns, g.gutterX, left, right) || !split(false, g.rows, g.gutterY, top, bottom)) return error("there is no room for that many");
    if (made.empty()) return error("choose columns, rows or margins");
    if (made.size() + (g.clear ? 0 : m_now.guides.size()) > kGuides) return error("that is more than 1000 guides");
    if (g.clear) m_now.guides.clear();
    m_now.guides.insert(m_now.guides.end(), made.begin(), made.end());
    return {};
}

// ---------------------------------------------------------------- history

Result<void> Document::takeSnapshot(std::string name, ShotFrom from) {
    if (m_shots.size() >= 200) return error("there are 200 snapshots already");
    State s = m_now;
    if (from == ShotFrom::Merged) {
        Document whole(m_now, "");
        whole.m_text = m_text;
        whole.m_set = m_set;
        if (auto done = whole.flattenAll(); !done) return done;
        s = whole.m_now;
    } else if (from == ShotFrom::Layer) {
        const Layer* a = active();
        if (!a) return error("no layer is selected");
        Layer alone = *a;
        alone.clipped = false;
        s.layers.clear();
        s.layers.push_back(std::move(alone));
        s.selected = {s.layers[0].id};
    }
    if (name.empty()) {  // Snapshot 1, 2, ...: the first number no other has
        const auto taken = [&](const std::string& n) { return std::ranges::any_of(m_shots, [&](const Entry& e) { return e.label == n; }); };
        for (int i = 1; name.empty() || taken(name); ++i) name = "Snapshot " + std::to_string(i);
    }
    m_shots.push_back({std::move(name), std::move(s)});
    return {};
}
Result<void> Document::toSnapshot(size_t index) {
    if (index > m_shots.size()) return error("no such snapshot");
    m_stroke.reset();
    m_before.reset();
    m_now = index == 0 ? m_opened : m_shots[index - 1].state;
    touchAll();
    return {};
}
Result<void> Document::nameSnapshot(size_t index, std::string name) {
    if (index == 0 || index > m_shots.size()) return error("no such snapshot");
    if (name.empty()) return error("a snapshot needs a name");
    m_shots[index - 1].label = std::move(name);
    return {};
}
Result<void> Document::dropSnapshot(size_t index) {
    if (index == 0) return error("the document as it was opened stays");
    if (index > m_shots.size()) return error("no such snapshot");
    m_shots.erase(m_shots.begin() + static_cast<std::ptrdiff_t>(index) - 1);
    return {};
}
std::vector<std::string> Document::snapshots() const {
    std::vector<std::string> names{"As opened"};
    for (const Entry& e : m_shots) names.push_back(e.label);
    return names;
}
void Document::clearHistory() {
    const bool changed = dirty();
    m_history = {{m_history[m_at].label, m_now}};
    m_at = 0;
    m_saved = changed ? static_cast<size_t>(-1) : 0;
}
Result<void> Document::dropStep() {
    if (m_at == 0) return error("this is where the document begins");
    const size_t from = m_at;
    goTo(from - 1);
    m_history.resize(from);
    if (m_saved >= from) m_saved = static_cast<size_t>(-1);
    return {};
}

void Document::commit(std::string label) {
    if (m_saved > m_at) m_saved = static_cast<size_t>(-1);  // the saved state was undone and is now gone
    m_history.resize(m_at + 1);
    m_history.push_back({std::move(label), m_now});
    if (m_history.size() > m_limit + 1) {  // the steps, and what they began from
        m_history.erase(m_history.begin());
        m_saved = m_saved == 0 || m_saved == static_cast<size_t>(-1) ? static_cast<size_t>(-1) : m_saved - 1;
    }
    m_at = m_history.size() - 1;
}
void Document::setHistoryLimit(size_t steps) {
    m_limit = std::clamp<size_t>(steps, 1, 1000);
    while (m_history.size() > m_limit + 1 && m_at > 0) {
        m_history.erase(m_history.begin());
        m_saved = m_saved == 0 || m_saved == static_cast<size_t>(-1) ? static_cast<size_t>(-1) : m_saved - 1;
        --m_at;
    }
}
void Document::setResolution(float ppi) {
    if (!std::isfinite(ppi)) return;
    m_now.ppi = std::clamp(ppi, 1.0f, 30000.0f);
}
void Document::restart() {
    m_history = {{m_history.front().label, m_now}};
    m_opened = m_now;
    m_shots.clear();
    m_at = m_saved = 0;
}
bool Document::goTo(size_t index) {
    if (index >= m_history.size()) return false;
    m_stroke.reset();
    m_before.reset();
    m_at = index;
    m_now = m_history[index].state;
    touchAll();
    return true;
}
bool Document::undo() { return m_at > 0 && goTo(m_at - 1); }
bool Document::redo() { return goTo(m_at + 1); }
void Document::restore(const Checkpoint& c) {
    m_now = c;
    touchAll();
}
std::vector<std::string> Document::historyLabels() const {
    std::vector<std::string> out;
    for (const Entry& e : m_history) out.push_back(e.label);
    return out;
}

// ---------------------------------------------------------------- pictures of it

void Document::touchAll() {
    m_view.clear();
    m_seen.all = true;
}
std::vector<Layer*> Document::chainTo(LayerId id) {
    std::vector<Layer*> chain;
    const auto go = [&](const auto& self, std::vector<Layer>& layers) -> bool {
        for (Layer& l : layers) {
            chain.push_back(&l);
            if (l.id == id || self(self, l.children)) return true;
            chain.pop_back();
        }
        return false;
    };
    go(go, m_now.layers);
    return chain;
}
void Document::touch(const Rect& changed) {
    if (changed.empty()) return;
    Rect r = changed;
    if (const Layer* a = active(); a && a->mask && m_now.onMask && a->mask->feather > 0) r = grownBy(r, 3 * static_cast<int>(std::ceil(a->mask->feather)) + 1);
    if (!m_now.selected.empty())
        for (const Layer* l : chainTo(m_now.selected.back())) {
            if (!hasEffects(*l)) continue;
            // A gradient is stretched over the whole shape, so a dab at its edge moves all of it.
            if (std::ranges::any_of(l->effects->list, [](const Effect& e) { return e.on && (e.type == Effect::Type::GradientOverlay || (e.type == Effect::Type::Stroke && e.useGradient)); })) return touchAll();
            r = grownBy(r, reachOf(*l));
        }
    m_seen.changed = unite(m_seen.changed, r);
    for (auto& [key, tile] : m_view) {
        const auto [level, ty, tx] = key;
        // In the pixels of that level, with two more on every side: a small copy averages its neighbours in, and a
        // layer's place is rounded there.
        const int one = 1 << level, x = floorDiv(r.x, one) - 2, y = floorDiv(r.y, one) - 2;
        const Rect at{x, y, floorDiv(r.right() - 1, one) + 3 - x, floorDiv(r.bottom() - 1, one) + 3 - y};
        const Rect hit = intersect(at, {tx * Raster::kTile, ty * Raster::kTile, Raster::kTile, Raster::kTile});
        if (!hit.empty()) tile.stale = unite(tile.stale, {hit.x - tx * Raster::kTile, hit.y - ty * Raster::kTile, hit.w, hit.h});
    }
}

std::vector<uint8_t> Document::flat(const Rect& r) const {
    std::vector<uint8_t> out(static_cast<size_t>(std::max(0, r.w)) * static_cast<size_t>(std::max(0, r.h)) * 4);
    flatten(nodesOf(m_now.layers), r, out.data());
    return out;
}

Rect Document::draw(const View& v, uint8_t* rgba, bool again) {
    if (v.width <= 0 || v.height <= 0 || v.zoom <= 0) return {};
    const int level = v.zoom >= 1 ? 0 : std::min(Raster::kLevels, static_cast<int>(std::floor(std::log2(1 / v.zoom) + 1e-9)));
    const double zoom = v.zoom * (1 << level);  // screen pixels per pixel of that level: 0.5 .. 1, or more
    const int lw = std::max(1, (m_now.width + (1 << level) - 1) >> level), lh = std::max(1, (m_now.height + (1 << level) - 1) >> level);

    Rect part{0, 0, v.width, v.height};
    if (again && !m_seen.all && m_seen.view == v && m_seen.width == m_now.width && m_seen.height == m_now.height && m_seen.selection == m_now.selection) {
        const Rect& c = m_seen.changed;
        if (c.empty()) return {};
        const double more = 3 << level;  // what the tiles redo, and the neighbour a pixel between two is mixed from
        const auto to = [&](double at, double corner, int limit) { return static_cast<int>(std::clamp(at * v.zoom + corner, -1.0, limit + 1.0)); };
        const int l = to(c.x - more, v.x, v.width) - 1, t = to(c.y - more, v.y, v.height) - 1;
        part = intersect(part, {l, t, to(c.right() + more, v.x, v.width) + 2 - l, to(c.bottom() + more, v.y, v.height) + 2 - t});
    }
    m_seen = {v, m_now.width, m_now.height, m_now.selection, {}, false};
    if (part.empty()) return {};

    // The tiles this part needs, flattened once and kept; what changed in them is flattened again.
    const auto edge = [&](double screen, double at, int limit) { return std::clamp(static_cast<int>(std::floor((screen - at) / zoom)), 0, limit - 1); };
    const int x0 = edge(part.x - 1, v.x, lw), x1 = edge(part.right() + 1, v.x, lw), y0 = edge(part.y - 1, v.y, lh), y1 = edge(part.bottom() + 1, v.y, lh);
    constexpr int kTile = Raster::kTile;
    const int tx0 = x0 / kTile, tx1 = x1 / kTile, ty0 = y0 / kTile, ty1 = y1 / kTile, across = tx1 - tx0 + 1;
    constexpr size_t kKeep = 1200;  // about 300 MB
    if (m_view.size() > kKeep) m_view.clear();
    std::vector<const uint8_t*> tiles(static_cast<size_t>(across) * (ty1 - ty0 + 1));
    std::vector<Node> nodes;
    struct Fresh { Rect r; uint8_t* tile; std::vector<uint8_t> px; };
    std::vector<Fresh> fresh;
    std::vector<Piece> pieces;
    for (int ty = ty0; ty <= ty1; ++ty)
        for (int tx = tx0; tx <= tx1; ++tx) {
            ViewTile& t = m_view[{level, ty, tx}];
            if (t.pixels.empty()) {
                t.pixels.resize(static_cast<size_t>(kTile) * kTile * 4);
                t.stale = {0, 0, kTile, kTile};
            }
            if (const Rect r = std::exchange(t.stale, {}); !r.empty()) {
                fresh.push_back({r, t.pixels.data(), std::vector<uint8_t>(static_cast<size_t>(r.w) * r.h * 4)});
                pieces.push_back({{tx * kTile + r.x, ty * kTile + r.y, r.w, r.h}, fresh.back().px.data()});
            }
            tiles[static_cast<size_t>(ty - ty0) * across + (tx - tx0)] = t.pixels.data();
        }
    if (!pieces.empty()) {
        nodes = nodesOf(m_now.layers, level);
        const Helper* card = helper();
        if (!card || !card->flatten || !card->flatten(nodes, pieces, level))
            for (const Piece& p : pieces) flatten(nodes, p.area, p.out, level);
        for (const Fresh& f : fresh)
            for (int y = 0; y < f.r.h; ++y)
                std::copy_n(f.px.data() + static_cast<size_t>(y) * f.r.w * 4, static_cast<size_t>(f.r.w) * 4, f.tile + (static_cast<size_t>(f.r.y + y) * kTile + f.r.x) * 4);
    }

    // Where every column of the screen reads. A pixel is one of the picture's when it is shown as a square, and when the
    // picture is at its own size on whole pixels; otherwise it lies between four.
    const auto whole = [](double d) { return d == std::floor(d); };
    const bool one = v.zoom >= 2 || (v.zoom == 1 && whole(v.x) && whole(v.y));
    struct Column { int left, right; float mix; bool in; };
    std::vector<Column> columns(static_cast<size_t>(part.w));
    for (int i = 0; i < part.w; ++i) {
        const int x = part.x + i;
        const double dx = (x + 0.5 - v.x) / v.zoom, lx = one ? dx : (x + 0.5 - v.x) / zoom - 0.5, left = std::floor(lx);
        const auto at = [&](double n) { return static_cast<int>(std::clamp(n, double(x0), double(x1))) - x0; };
        columns[static_cast<size_t>(i)] = {at(left) * 4, at(left + 1) * 4, static_cast<float>(lx - left), dx >= 0 && dx < m_now.width};
    }
    const Raster* sel = v.ants >= 0 ? m_now.selection.get() : nullptr;
    const float dash = std::max(1.0f, v.antsScale);
    const int square = static_cast<int>(8 * dash), boardX = static_cast<int>(std::floor(v.x)), boardY = static_cast<int>(std::floor(v.y));

    JobSystem::instance().parallelFor(0, static_cast<size_t>(part.h), 16, [&](size_t from, size_t to) {
        std::vector<uint8_t> selRow(sel ? static_cast<size_t>(m_now.width) + 2 : 0), selNext(selRow.size());
        std::array<std::vector<uint8_t>, 2> rows;  // of the level, from x0 to x1
        std::array<int, 2> held{-1, -1};
        // Kept by whether the number is even, so a line's two never take each other's place.
        const auto rowOf = [&](double wanted) {
            const int y = static_cast<int>(std::clamp(wanted, double(y0), double(y1)));
            const auto slot = static_cast<size_t>(y & 1);
            if (held[slot] == y) return rows[slot].data();
            rows[slot].resize(static_cast<size_t>(x1 - x0 + 1) * 4);
            uint8_t* o = rows[slot].data();
            for (int tx = tx0; tx <= tx1; ++tx) {
                const int l = std::max(x0, tx * kTile), r = std::min(x1, tx * kTile + kTile - 1);
                const uint8_t* p = tiles[static_cast<size_t>(y / kTile - ty0) * across + (tx - tx0)] + (static_cast<size_t>(y % kTile) * kTile + (l - tx * kTile)) * 4;
                o = std::copy_n(p, static_cast<size_t>(r - l + 1) * 4, o);
            }
            held[slot] = y;
            return rows[slot].data();
        };
        for (size_t line = from; line < to; ++line) {
            const int y = part.y + static_cast<int>(line);
            uint8_t* o = rgba + (static_cast<size_t>(y) * static_cast<size_t>(v.width) + part.x) * 4;
            const double dy = (y + 0.5 - v.y) / v.zoom;
            if (sel) {
                const auto readSel = [&](int sy, std::vector<uint8_t>& into) {
                    if (sy < 0 || sy >= m_now.height) std::ranges::fill(into, uint8_t{0});
                    else sel->readRow(-1, sy, m_now.width + 2, into.data());
                };
                readSel(static_cast<int>(std::floor(dy)), selRow);
                readSel(static_cast<int>(std::floor((y + 1.5 - v.y) / v.zoom)), selNext);
            }
            const bool inY = dy >= 0 && dy < m_now.height;
            const double ly = one ? dy : (y + 0.5 - v.y) / zoom - 0.5, up = std::floor(ly);
            const float fy = static_cast<float>(ly - up);
            const uint8_t* above = inY ? rowOf(up) : nullptr;
            const uint8_t* below = inY && !one ? rowOf(up + 1) : nullptr;
            for (int i = 0; i < part.w; ++i, o += 4) {
                const Column& at = columns[static_cast<size_t>(i)];
                const int x = part.x + i;
                if (!inY || !at.in) {
                    o[0] = o[1] = o[2] = o[3] = 0;
                } else if (one && above[at.left + 3] == 255) {
                    std::copy_n(above + at.left, 4, o);
                } else {
                    float c[4];
                    if (one) {
                        for (int k = 0; k < 4; ++k) c[k] = above[at.left + k];
                    } else {
                        const float fx = at.mix;
                        const uint8_t* q[4] = {above + at.left, above + at.right, below + at.left, below + at.right};
                        const float w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
                        float sum[4] = {};
                        for (int k = 0; k < 4; ++k) {
                            const float a = w[k] * q[k][3];
                            sum[0] += a * q[k][0]; sum[1] += a * q[k][1]; sum[2] += a * q[k][2]; sum[3] += a;
                        }
                        c[3] = sum[3];
                        for (int k = 0; k < 3; ++k) c[k] = sum[3] > 0 ? sum[k] / sum[3] : 0;
                    }
                    const float a = c[3] / 255;
                    const float board = a >= 1 ? 0 : (((x - boardX) / square + (y - boardY) / square) & 1) ? 204.0f : 255.0f;
                    for (int k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>(c[k] * a + board * (1 - a) + 0.5f);
                    o[3] = 255;
                }
                if (sel) {
                    // The outline runs where one screen pixel is selected and its neighbour is not.
                    const auto on = [&](const std::vector<uint8_t>& row, double d) {
                        const int n = static_cast<int>(std::floor(d));
                        return n >= -1 && n <= m_now.width && row[static_cast<size_t>(n + 1)] > 127;
                    };
                    const double dx = (x + 0.5 - v.x) / v.zoom;
                    const bool here = on(selRow, dx), right = on(selRow, (x + 1.5 - v.x) / v.zoom), under = on(selNext, dx);
                    if (here != right || here != under) {
                        const bool white = (static_cast<int>(static_cast<float>(x + y) / dash) + v.ants) % 8 < 4;
                        o[0] = o[1] = o[2] = white ? 255 : 0;
                        o[3] = 255;
                    }
                }
            }
        }
    });
    return part;
}

void Document::thumbnail(LayerId id, int mask, int w, int h, uint8_t* rgba) const {
    const Layer* l = find(id);
    if (w <= 0 || h <= 0) return;
    std::fill_n(rgba, static_cast<size_t>(w) * h * 4, uint8_t{0});
    if (!l) return;
    const double zoom = std::min(double(w) / m_now.width, double(h) / m_now.height);
    const int level = zoom >= 1 ? 0 : std::min(Raster::kLevels, static_cast<int>(std::floor(std::log2(1 / zoom))));
    const double back = 1 / (zoom * (1 << level));
    const int lw = std::max(1, m_now.width >> level), lh = std::max(1, m_now.height >> level);
    const double ox = (w - m_now.width * zoom) / 2, oy = (h - m_now.height * zoom) / 2;
    std::vector<Layer> one;
    std::vector<Node> nodes;
    if (!mask) {
        one.push_back(*l);
        one[0].visible = true;
        one[0].clipped = false;
        one[0].opacity = one[0].fill = 1;
        one[0].blend = Blend::Normal;
        one[0].mask.reset();
        one[0].effects.reset();  // the row shows what is painted; its effects are listed under it
        nodes = nodesOf(one, level);
    }
    std::vector<uint8_t> row(static_cast<size_t>(lw) * 4);
    for (int y = 0; y < h; ++y) {
        const double sy = (y + 0.5 - oy) * back;
        if (sy < 0 || sy >= lh) continue;
        if (mask) {
            const Raster* grey = mask == 2 ? (l->smart ? l->smart->mask.get() : nullptr) : l->mask ? l->mask->grey.get() : nullptr;
            if (!grey) { if (mask == 2) std::fill(row.begin(), row.end(), uint8_t{255}); else continue; }
            else grey->readRow(-halved(mask == 2 ? l->smart->maskX : l->mask->x, level), static_cast<int>(sy) - halved(mask == 2 ? l->smart->maskY : l->mask->y, level), lw, row.data(), level);
        } else {
            flatten(nodes, {0, static_cast<int>(sy), lw, 1}, row.data(), level);
        }
        for (int x = 0; x < w; ++x) {
            const double sx = (x + 0.5 - ox) * back;
            if (sx < 0 || sx >= lw) continue;
            uint8_t* o = rgba + (static_cast<size_t>(y) * w + x) * 4;
            if (mask) {
                o[0] = o[1] = o[2] = row[static_cast<size_t>(sx)];
            } else {
                const uint8_t* p = row.data() + static_cast<size_t>(sx) * 4;
                const int board = ((x / 4 + y / 4) & 1) ? 204 : 255;
                for (int c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>((p[c] * p[3] + board * (255 - p[3]) + 127) / 255);
            }
            o[3] = 255;
        }
    }
}

} // namespace qd::photo
