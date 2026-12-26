// Draft Core engine - smart objects: layers that hold a document of their own and are drawn from it, with filters that stay
// filters. Nothing that is done to such a layer touches what it holds.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"

namespace qd::photo {
namespace {
Error error(std::string why) { return makeError(std::move(why)); }
Layer pixelsAt(std::shared_ptr<const Raster> px, int x, int y) {
    Layer l;
    l.pixels = std::move(px);
    l.x = x;
    l.y = y;
    return l;
}
// Where each of them stays 0..1 `from` and becomes `to` by the grey of `how`; all three in the document's own places.
Raster between(const Raster& from, const Raster& to, const std::function<float(int, int, const uint8_t*)>& how, const Raster* grey, int gx, int gy) {
    const Rect r = unite(from.inked(), to.inked());
    Raster out(4);
    if (r.empty()) return out;
    out.edit(r, [&](const Rect& part, uint8_t* p, int stride) {
        std::vector<uint8_t> a(static_cast<size_t>(part.w) * 4), b(a.size()), g(static_cast<size_t>(part.w), 255);
        for (int y = 0; y < part.h; ++y) {
            from.readRow(part.x, part.y + y, part.w, a.data());
            to.readRow(part.x, part.y + y, part.w, b.data());
            if (grey) grey->readRow(part.x - gx, part.y + y - gy, part.w, g.data());
            uint8_t* o = p + static_cast<size_t>(y) * stride;
            for (size_t x = 0; x < static_cast<size_t>(part.w); ++x, o += 4) {
                const float k = how(static_cast<int>(x), y, &g[x]);
                const float fa = a[x * 4 + 3] * (1 - k), fb = b[x * 4 + 3] * k, all = fa + fb;
                for (size_t c = 0; c < 3; ++c) o[c] = all > 0 ? static_cast<uint8_t>((a[x * 4 + c] * fa + b[x * 4 + c] * fb) / all + 0.5f) : 0;
                o[3] = static_cast<uint8_t>(all + 0.5f);
            }
        }
    });
    out.prune();
    return out;
}
// What a layer shows, its effects too, in the document's places.
Rect shownBy(const Layer& l) {
    Rect r;
    if (l.kind == Kind::Group) for (const Layer& c : l.children) r = unite(r, shownBy(c));
    else if (l.pixels) { r = l.pixels->inked(); if (!r.empty()) { r.x += l.x; r.y += l.y; } }
    if (l.effects && l.effects->active() && !r.empty()) { const int by = static_cast<int>(std::ceil(l.effects->reach())); r = {r.x - by, r.y - by, r.w + 2 * by, r.h + 2 * by}; }
    return r;
}
void numbered(std::vector<Layer>& layers, LayerId& next) {
    for (Layer& l : layers) { l.id = next++; numbered(l.children, next); }
}
void allLayers(std::vector<Layer>& layers, const std::function<void(Layer&)>& fn) {
    for (Layer& l : layers) { fn(l); allLayers(l.children, fn); }
}
}  // namespace

std::shared_ptr<const Raster> Document::lookOf(const State& inside) {
    const Rect page{0, 0, inside.width, inside.height};
    auto px = std::make_shared<Raster>(4);
    std::vector<uint8_t> flat8(static_cast<size_t>(page.w) * page.h * 4);
    flatten(nodesOf(inside.layers), page, flat8.data());
    px->write(page, flat8.data());
    px->prune();
    return px;
}

// The first `count` of its filters over `from`, which is in the document's own places. One that cannot be done leaves the
// picture as it is, but for the one that `must` be.
Result<Raster> Document::smartDone(const Raster& from, const Smart& s, size_t count, int must) const {
    Raster now = from;
    if (!s.filtersOn) return now;
    for (size_t i = 0; i < std::min(count, s.filters.size()); ++i) {
        const SmartFilter& f = s.filters[i];
        if (!f.on || f.opacity <= 0) continue;
        Document one(m_now.width, m_now.height);
        one.m_now.ppi = m_now.ppi;
        const LayerId id = one.add(pixelsAt(std::make_shared<const Raster>(now), 0, 0));
        if (auto r = run(one, f.command, f.args); !r) {
            if (static_cast<int>(i) == must) return r.error();
            continue;
        }
        if (one.m_net) m_net = one.m_net;
        const Layer& made = *one.find(id);
        Raster after(4);
        if (made.x == 0 && made.y == 0) after = *made.pixels;
        else after = transformed(*made.pixels, Affine::move(made.x, made.y));
        if (f.blend != Blend::Normal) {  // its colours laid over what was there, and its own shape
            State both;
            both.width = m_now.width;
            both.height = m_now.height;
            both.layers.push_back(pixelsAt(std::make_shared<const Raster>(now), 0, 0));
            both.layers.push_back(pixelsAt(std::make_shared<const Raster>(after), 0, 0));
            both.layers.back().blend = f.blend;
            const Rect r = unite(now.inked(), after.inked());
            if (!r.empty()) {
                std::vector<uint8_t> px(static_cast<size_t>(r.w) * r.h * 4);
                flatten(nodesOf(both.layers), r, px.data());
                const std::vector<uint8_t> own = after.read(r);
                for (size_t k = 3; k < px.size(); k += 4) px[k] = own[k];
                Raster mixed(4);
                mixed.write(r, px.data());
                after = std::move(mixed);
            }
        }
        now = f.opacity >= 1 ? std::move(after) : between(now, after, [k = f.opacity](int, int, const uint8_t*) { return k; }, nullptr, 0, 0);
    }
    if (s.mask) return between(from, now, [](int, int, const uint8_t* g) { return static_cast<float>(*g) / 255.0f; }, s.mask.get(), s.maskX, s.maskY);
    return now;
}

Result<void> Document::repaintSmart(Layer& l, bool filters, int must) {
    const Smart& s = *l.smart;
    const Affine& m = l.at;
    if (!s.bends.empty()) {
        const Rect in = s.look->inked();
        const Net net = netOf(in.empty() ? Rect{0, 0, 1, 1} : in, [&](Spot p) {
            for (const Smart::Bent& b : s.bends) p = b.by({b.before.a * p.x + b.before.c * p.y + b.before.e, b.before.b * p.x + b.before.d * p.y + b.before.f});
            return Spot{m.a * p.x + m.c * p.y + m.e, m.b * p.x + m.d * p.y + m.f};
        });
        l.pixels = std::make_shared<const Raster>(throughNet(*s.look, 0, 0, net, round({0, 0, 1, 1})));
        l.x = l.y = 0;
    } else if (m.onlyMoves() && m.e == std::floor(m.e) && m.f == std::floor(m.f)) {
        l.pixels = s.look;
        l.x = static_cast<int>(m.e);
        l.y = static_cast<int>(m.f);
    } else {
        l.pixels = std::make_shared<const Raster>(transformed(*s.look, m));
        l.x = l.y = 0;
    }
    if (!filters || !s.filtersOn || std::ranges::none_of(s.filters, [](const SmartFilter& f) { return f.on && f.opacity > 0; })) return {};
    const Raster from = l.x || l.y ? transformed(*l.pixels, Affine::move(l.x, l.y)) : *l.pixels;
    auto done = smartDone(from, s, s.filters.size(), must);
    if (!done) return done.error();
    l.pixels = std::make_shared<const Raster>(std::move(*done));
    l.x = l.y = 0;
    return {};
}

bool Document::onSmart() const {
    const Layer* a = active();
    return a && a->kind == Kind::Smart && !(m_now.onMask && a->mask);
}

Result<void> Document::toSmart() {
    const std::vector<LayerId> ids = tops();
    if (ids.empty()) return error("no layer is selected");
    Rect box;
    for (const LayerId id : ids) {
        if (find(id)->locked) return error("\"" + find(id)->name + "\" is locked");
        box = unite(box, shownBy(*find(id)));
    }
    if (box.empty()) return error("there is nothing on this layer yet");
    if (box.w > 60000 || box.h > 60000) return error("the layer is too large to become a smart object");
    // They go in as they lie, from the lowest up, and the new layer stands where the highest of them stood.
    std::vector<Layer> taken;
    Layer out;
    const std::function<void(std::vector<Layer>&)> take = [&](std::vector<Layer>& list) {
        for (size_t i = 0; i < list.size();) {
            if (std::ranges::find(ids, list[i].id) == ids.end()) { take(list[i].children); ++i; continue; }
            taken.push_back(std::move(list[i]));
            if (taken.size() < ids.size()) { list.erase(list.begin() + static_cast<std::ptrdiff_t>(i)); continue; }
            Layer& top = taken.back();
            out.id = m_nextId++;
            out.kind = Kind::Smart;
            out.name = top.name;
            out.visible = std::ranges::any_of(taken, &Layer::visible);
            out.clipped = taken.front().clipped;
            if (taken.size() == 1) {  // how it lies on the others stays its own; how it looks goes in
                out.opacity = std::exchange(top.opacity, 1.0f);
                out.blend = std::exchange(top.blend, top.kind == Kind::Group ? Blend::PassThrough : Blend::Normal);
                if (out.blend == Blend::PassThrough) out.blend = Blend::Normal;
                if (!top.effects) out.fill = std::exchange(top.fill, 1.0f);
                top.visible = true;
            }
            list[i] = out;
            ++i;
        }
    };
    take(m_now.layers);
    taken.front().clipped = false;
    auto inside = std::make_shared<State>();
    inside->width = box.w;
    inside->height = box.h;
    inside->ppi = m_now.ppi;
    for (Layer& l : taken) moveLayer(l, Affine::move(-box.x, -box.y));
    allLayers(taken, [&](Layer& l) { for (auto* k : {&l.mask, &l.outline}) if (*k && !(*k)->linked) { (*k)->x -= box.x; (*k)->y -= box.y; } });
    inside->layers = std::move(taken);
    inside->selected = {inside->layers.back().id};
    Smart s;
    s.source = m_nextId++;
    s.look = lookOf(*inside);
    s.inside = std::move(inside);
    Layer& l = *findNow(out.id);
    l.at = Affine::move(box.x, box.y);
    l.smart = std::make_shared<const Smart>(std::move(s));
    (void)repaintSmart(l);
    m_now.selected = {out.id};
    m_now.onMask = false;
    touchAll();
    return {};
}

Result<LayerId> Document::addSmart(State inside, std::string name, Point middle) {
    inside.selection.reset();
    inside.onMask = false;
    Layer l;
    l.kind = Kind::Smart;
    l.name = std::move(name);
    l.at = Affine::move(std::round(middle.x - inside.width / 2.0), std::round(middle.y - inside.height / 2.0));
    Smart s;
    s.source = m_nextId++;
    s.look = lookOf(inside);
    s.file = l.name;
    s.inside = std::make_shared<const State>(std::move(inside));
    l.smart = std::make_shared<const Smart>(std::move(s));
    if (auto r = repaintSmart(l); !r) return r.error();
    return add(std::move(l));
}

Result<void> Document::smartCopy() {
    if (!onSmart()) return error("the layer is not a smart object");
    if (auto r = duplicate(); !r) return r;
    Layer& l = *findNow(m_now.selected.back());
    Smart s = *l.smart;
    s.source = m_nextId++;
    l.smart = std::make_shared<const Smart>(std::move(s));
    return {};
}

Result<void> Document::smartToLayers() {
    const Layer* a = active();
    if (!a || a->kind != Kind::Smart) return error("the layer is not a smart object");
    if (a->locked) return error("\"" + a->name + "\" is locked");
    Layer& l = *findNow(a->id);
    std::vector<Layer> list = l.smart->inside->layers;
    numbered(list, m_nextId);
    for (const Smart::Bent& b : l.smart->bends) { transformAll(list, b.before); for (Layer& k : list) bendLayer(k, b.by); }
    transformAll(list, l.at);
    allLayers(list, [&](Layer& k) { for (auto* m : {&k.mask, &k.outline}) if (*m && !(*m)->linked && l.at.onlyMoves()) { (*m)->x += static_cast<int>(l.at.e); (*m)->y += static_cast<int>(l.at.f); } });
    Layer g;
    g.kind = Kind::Group;
    g.id = l.id;
    g.name = l.name;
    g.visible = l.visible;
    g.clipped = l.clipped;
    g.opacity = l.opacity;
    g.fill = l.fill;
    g.blend = l.blend == Blend::Normal && l.opacity >= 1 && !l.effects ? Blend::PassThrough : l.blend;
    g.mask = l.mask;
    g.outline = l.outline;
    g.effects = l.effects;
    g.children = std::move(list);
    l = std::move(g);
    m_now.onMask = false;
    touchAll();
    return {};
}

Result<void> Document::putInside(LayerId id, State inside, std::string file, bool everyCopy) {
    const Layer* one = find(id);
    if (!one || one->kind != Kind::Smart) return error("the layer is not a smart object");
    const uint32_t source = one->smart->source;
    inside.selection.reset();
    inside.onMask = false;
    const auto what = std::make_shared<const State>(std::move(inside));
    const auto look = lookOf(*what);
    allLayers(m_now.layers, [&](Layer& l) {
        if (l.kind != Kind::Smart || (l.id != id && (!everyCopy || l.smart->source != source))) return;
        Smart s = *l.smart;
        // The middle stays where it is, and one pixel of it as large as it was.
        l.at = l.at * Affine::move((s.inside->width - what->width) / 2.0, (s.inside->height - what->height) / 2.0);
        s.inside = what;
        s.look = look;
        if (!file.empty()) s.file = file;
        l.smart = std::make_shared<const Smart>(std::move(s));
        (void)repaintSmart(l);
    });
    touchAll();
    return {};
}

Result<void> Document::changeSmart(LayerId id, const std::function<Result<void>(Smart&)>& fn, int must) {
    Layer* l = findNow(id);
    if (!l || l->kind != Kind::Smart) return error("the layer is not a smart object");
    if (l->locked) return error("\"" + l->name + "\" is locked");
    Smart s = *l->smart;
    if (auto r = fn(s); !r) return r;
    l->smart = std::make_shared<const Smart>(std::move(s));
    touchAll();
    return repaintSmart(*l, true, must);
}

Result<void> Document::addSmartFilter(SmartFilter f, int at) {
    const Layer* a = active();
    if (!a || a->kind != Kind::Smart) return error("the layer is not a smart object");
    if (!a->visible) return error("\"" + a->name + "\" is hidden");
    if (a->smart->look->inked().empty()) return error("there is nothing on this layer yet");
    const auto selected = m_now.selection;
    return changeSmart(a->id, [&](Smart& s) -> Result<void> {
        if (at >= 0) {
            if (at >= static_cast<int>(s.filters.size())) return error("there is no such filter on the layer");
            SmartFilter& was = s.filters[static_cast<size_t>(at)];
            f.on = was.on;
            f.blend = was.blend;
            f.opacity = was.opacity;
            was = std::move(f);
            return {};
        }
        if (s.filters.size() >= 100) return error("there is room for 100 filters");
        if (s.filters.empty() && selected) { s.mask = selected; s.maskX = s.maskY = 0; }
        s.filters.push_back(std::move(f));
        s.filtersOn = true;
        return {};
    }, at >= 0 ? at : static_cast<int>(a->smart->filters.size()));
}

}  // namespace qd::photo
