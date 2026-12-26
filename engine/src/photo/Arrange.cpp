// Draft Core engine - the menu commands that look at the whole picture or at several layers at once: merging what is
// seen, lining layers up, trimming and turning the page, automatic tone, and selections grown from colour.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/photo/Document.h"

namespace qd::photo {
namespace {

Error error(std::string m) { return Error{std::move(m)}; }

// Everything a layer can paint on: its pixels and what its effects add round them.
Rect paintedBy(const Layer& l) {
    Rect r;
    for (const Layer& c : l.children) r = unite(r, paintedBy(c));
    if (l.pixels && l.kind != Kind::Group) {
        const Rect in = l.pixels->inked();
        if (!in.empty()) r = {in.x + l.x, in.y + l.y, in.w, in.h};
    }
    if (l.effects && l.effects->active() && !r.empty()) {
        const int by = static_cast<int>(std::ceil(l.effects->reach()));
        r = {r.x - by, r.y - by, r.w + 2 * by, r.h + 2 * by};
    }
    return r;
}

// Takes the hidden layers out of what is about to become one picture, so that merging loses nothing.
void takeHidden(std::vector<Layer>& from, std::vector<Layer>& into) {
    bool base = true;  // whether what a clipped layer clips to is seen
    std::vector<Layer> seen;
    for (Layer& l : from) {
        if (!l.clipped) base = l.visible;
        if (!l.visible || !base) { into.push_back(std::move(l)); continue; }
        takeHidden(l.children, into);
        seen.push_back(std::move(l));
    }
    from = std::move(seen);
}

bool anyLocked(const std::vector<Layer>& layers) {
    return std::ranges::any_of(layers, [](const Layer& l) { return l.locked || anyLocked(l.children); });
}

} // namespace

// ---------------------------------------------------------------- layers

void Document::selectAllLayers() {
    m_now.selected.clear();
    for (const Layer& l : m_now.layers) m_now.selected.push_back(l.id);
    m_now.onMask = false;
}
void Document::selectNoLayer() {
    m_now.selected.clear();
    m_now.onMask = false;
}

Result<void> Document::mergeVisible() {
    std::vector<Layer>& all = m_now.layers;
    std::vector<Layer> out, seen, hidden;
    const Layer* lowest = nullptr;
    bool base = true;
    size_t at = 0;
    for (const Layer& l : all) {
        if (!l.clipped) base = l.visible;
        const bool in = l.visible && base;
        if (in && !lowest) { lowest = &l; at = out.size(); }
        (in ? seen : out).push_back(l);
    }
    if (!lowest) return error("no layer is visible");
    if (seen.size() == 1 && lowest->kind != Kind::Group && !lowest->mask && !lowest->effects) return error("only one layer is visible");
    if (anyLocked(seen)) return error("a visible layer is locked");
    Layer made;
    made.id = lowest->id;
    made.name = lowest->name;
    for (Layer& l : seen) takeHidden(l.children, hidden);
    Rect box;
    for (const Layer& l : seen) box = unite(box, paintedBy(l));
    auto px = std::make_shared<Raster>(4);
    if (!box.empty()) {
        std::vector<uint8_t> flat8(static_cast<size_t>(box.w) * box.h * 4);
        flatten(nodesOf(seen), box, flat8.data());
        px->write(box, flat8.data());
        px->prune();
    }
    made.pixels = std::move(px);
    m_now.selected = {made.id};
    m_now.onMask = false;
    for (Layer& l : hidden) { l.visible = false; l.clipped = false; }
    hidden.insert(hidden.begin(), std::move(made));
    out.insert(out.begin() + static_cast<std::ptrdiff_t>(at), std::make_move_iterator(hidden.begin()), std::make_move_iterator(hidden.end()));
    all = std::move(out);
    touchAll();
    return {};
}

Result<void> Document::reverseOrder() {
    const std::vector<LayerId> ids = tops();
    if (ids.size() < 2) return error("select two layers or more");
    // They trade places, wherever each of them is; the layers between stay.
    std::vector<Layer> copies;
    for (const LayerId id : ids) copies.push_back(*find(id));
    std::vector<Layer*> places;
    for (const LayerId id : ids) places.push_back(findNow(id));
    for (size_t i = 0; i < places.size(); ++i) *places[i] = std::move(copies[copies.size() - 1 - i]);
    touchAll();
    return {};
}

Result<void> Document::alignLayers(std::string_view how) {
    std::vector<LayerId> ids = tops();
    if (ids.empty()) return error("no layer is selected");
    std::erase_if(ids, [&](LayerId id) { return bounds(id).empty(); });
    if (ids.empty()) return error("there is nothing on this layer yet");
    for (const LayerId id : ids) if (find(id)->locked) return error("\"" + find(id)->name + "\" is locked");
    // To the selection when there is one; several layers to each other; one alone to the page.
    Rect to = selectionBox();
    if (to.empty() && ids.size() > 1) for (const LayerId id : ids) to = unite(to, bounds(id));
    if (to.empty()) to = area();
    for (const LayerId id : ids) {
        const Rect b = bounds(id);
        int dx = 0, dy = 0;
        if (how == "left") dx = to.x - b.x;
        else if (how == "right") dx = to.right() - b.right();
        else if (how == "center") dx = to.x + (to.w - b.w) / 2 - b.x;
        else if (how == "top") dy = to.y - b.y;
        else if (how == "bottom") dy = to.bottom() - b.bottom();
        else if (how == "middle") dy = to.y + (to.h - b.h) / 2 - b.y;
        else return error("unknown alignment");
        moveLayer(*findNow(id), Affine::move(dx, dy));
    }
    touchAll();
    return {};
}

Result<void> Document::distributeLayers(std::string_view how) {
    const bool gaps = how == "horizontal" || how == "vertical";
    const bool across = how == "left" || how == "center" || how == "right" || how == "horizontal";
    if (!across && how != "top" && how != "middle" && how != "bottom" && how != "vertical") return error("unknown distribution");
    struct One { LayerId id; Rect box; double at; };
    std::vector<One> all;
    for (const LayerId id : tops()) {
        const Rect b = bounds(id);
        if (b.empty()) continue;
        if (find(id)->locked) return error("\"" + find(id)->name + "\" is locked");
        const double low = across ? b.x : b.y, size = across ? b.w : b.h;
        const bool far = how == "right" || how == "bottom", mid = how == "center" || how == "middle" || gaps;
        all.push_back({id, b, far ? low + size : mid ? low + size / 2 : low});
    }
    if (all.size() < 3) return error("select three layers or more");
    std::ranges::stable_sort(all, {}, &One::at);
    double next = 0, step = 0;
    if (gaps) {
        const auto low = [&](const One& o) { return across ? o.box.x : o.box.y; };
        const auto size = [&](const One& o) { return across ? o.box.w : o.box.h; };
        double inner = low(all.back()) - (low(all.front()) + size(all.front()));
        for (size_t i = 1; i + 1 < all.size(); ++i) inner -= size(all[i]);
        step = inner / static_cast<double>(all.size() - 1);
        next = low(all.front()) + size(all.front()) + step;
        for (size_t i = 1; i + 1 < all.size(); ++i) {
            const double by = std::round(next - low(all[i]));
            moveLayer(*findNow(all[i].id), Affine::move(across ? by : 0, across ? 0 : by));
            next += size(all[i]) + step;
        }
    } else {
        step = (all.back().at - all.front().at) / static_cast<double>(all.size() - 1);
        for (size_t i = 1; i + 1 < all.size(); ++i) {
            const double by = std::round(all.front().at + step * static_cast<double>(i) - all[i].at);
            moveLayer(*findNow(all[i].id), Affine::move(across ? by : 0, across ? 0 : by));
        }
    }
    touchAll();
    return {};
}

Result<void> Document::removeHidden() {
    std::vector<LayerId> gone;
    const auto look = [&](const auto& self, const std::vector<Layer>& list) -> void {
        for (const Layer& l : list) {
            if (!l.visible) gone.push_back(l.id);
            else self(self, l.children);
        }
    };
    look(look, m_now.layers);
    if (gone.empty()) return error("no layer is hidden");
    const std::vector<LayerId> before = m_now.selected;
    m_now.selected = std::move(gone);
    if (auto r = remove(); !r) return r;
    std::vector<LayerId> left = before;
    std::erase_if(left, [&](LayerId id) { return !find(id); });
    if (!left.empty()) m_now.selected = std::move(left);
    return {};
}

// ---------------------------------------------------------------- the page

Result<void> Document::trim(TrimBy by, bool top, bool bottom, bool left, bool right) {
    const Rect page = area();
    const std::vector<uint8_t> px = flat(page);
    const auto at = [&](int x, int y) { return px.data() + (static_cast<size_t>(y) * page.w + x) * 4; };
    std::array<uint8_t, 4> plain{};
    if (by != TrimBy::Transparent) std::copy_n(by == TrimBy::TopLeft ? at(0, 0) : at(page.w - 1, page.h - 1), 4, plain.begin());
    const bool clear = by == TrimBy::Transparent || plain[3] == 0;
    const auto same = [&](const uint8_t* p) { return clear ? p[3] == 0 : std::equal(plain.begin(), plain.end(), p); };
    int x0 = page.w, y0 = page.h, x1 = 0, y1 = 0;
    for (int y = 0; y < page.h; ++y)
        for (int x = 0; x < page.w; ++x)
            if (!same(at(x, y))) { x0 = std::min(x0, x); x1 = std::max(x1, x + 1); y0 = std::min(y0, y); y1 = y + 1; }
    if (x1 <= x0) return error("the whole picture is what would be trimmed");
    if (!left) x0 = 0;
    if (!right) x1 = page.w;
    if (!top) y0 = 0;
    if (!bottom) y1 = page.h;
    const Rect keep{x0, y0, x1 - x0, y1 - y0};
    if (keep == page) return error("there is nothing to trim");
    return crop(keep, false);
}

Result<void> Document::revealAll() {
    Rect r = area();
    for (const Layer& l : m_now.layers) r = unite(r, paintedBy(l));
    if (r == area()) return error("nothing is outside the canvas");
    if (r.w > 300000 || r.h > 300000) return error("the picture would be larger than 300000 pixels");
    return crop(r, false);
}

Result<void> Document::turnBy(double degrees) {
    if (!std::isfinite(degrees)) return error("not an angle");
    degrees = std::fmod(degrees, 360.0);
    if (degrees == 0) return error("the angle is zero");
    if (std::fmod(degrees, 90.0) == 0) return turn(static_cast<int>(degrees / 90));
    const double t = degrees * 3.14159265358979323846 / 180, c = std::cos(t), s = std::sin(t);
    const double w = m_now.width, h = m_now.height;
    // Rounded up with a hair to spare, so that no corner is cut and none grows a pixel by a rounding error.
    const int nw = static_cast<int>(std::ceil(std::fabs(w * c) + std::fabs(h * s) - 1e-6)), nh = static_cast<int>(std::ceil(std::fabs(w * s) + std::fabs(h * c) - 1e-6));
    if (nw > 300000 || nh > 300000) return error("the picture would be larger than 300000 pixels");
    std::vector<LayerId> unlinked;
    const auto each = [&](const auto& self, std::vector<Layer>& list) -> void {
        for (Layer& l : list) {
            if (l.mask && !l.mask->linked) { l.mask->linked = true; unlinked.push_back(l.id); }
            self(self, l.children);
        }
    };
    each(each, m_now.layers);
    transformAll(m_now.layers, Affine::move(nw / 2.0, nh / 2.0) * Affine{c, s, -s, c, 0, 0} * Affine::move(-w / 2, -h / 2));
    for (const LayerId id : unlinked) findNow(id)->mask->linked = false;
    m_now.width = nw;
    m_now.height = nh;
    m_now.selection.reset();
    touchAll();
    return {};
}

// ---------------------------------------------------------------- tone

Result<std::array<std::array<uint64_t, 256>, 3>> Document::histogram() const {
    const Layer* a = active();
    if (!a) return error("no layer is selected");
    if (a->kind != Kind::Pixel || m_now.onMask) return error("select a layer of pixels");
    std::array<std::array<uint64_t, 256>, 3> n{};
    Rect r = bounds(a->id);
    if (m_now.selection) r = intersect(r, selectionBox());
    if (r.empty()) return error(m_now.selection ? "the selection holds nothing of this layer" : "there is nothing on this layer yet");
    std::vector<uint8_t> row(static_cast<size_t>(r.w) * 4), sel(static_cast<size_t>(r.w), 255);
    uint64_t seen = 0;
    for (int y = r.y; y < r.bottom(); ++y) {
        if (!a->pixels->readRow(r.x - a->x, y - a->y, r.w, row.data())) continue;
        if (m_now.selection) m_now.selection->readRow(r.x, y, r.w, sel.data());
        for (size_t x = 0; x < sel.size(); ++x) {
            if (sel[x] < 128 || row[x * 4 + 3] == 0) continue;
            ++seen;
            for (size_t c = 0; c < 3; ++c) ++n[c][row[x * 4 + c]];
        }
    }
    if (!seen) return error("the selection holds nothing of this layer");
    return n;
}

Result<void> Document::autoTone(AutoTone how) {
    const auto counted = histogram();
    if (!counted) return counted.error();
    const auto& n = counted.value();
    // The darkest and lightest that are more than a stray pixel: a thousandth of the picture on either side is let go.
    struct Ends { int lo, hi; double mean; };
    std::array<Ends, 3> e{};
    for (size_t c = 0; c < 3; ++c) {
        uint64_t all = 0;
        for (const uint64_t k : n[c]) all += k;
        const uint64_t skip = all / 1000;
        int lo = 0, hi = 255;
        for (uint64_t k = 0; lo < 255 && (k += n[c][static_cast<size_t>(lo)]) <= skip;) ++lo;
        for (uint64_t k = 0; hi > 0 && (k += n[c][static_cast<size_t>(hi)]) <= skip;) --hi;
        if (hi <= lo) { lo = 0; hi = 255; }  // one tone has nothing to spread
        double sum = 0;
        for (int v = 0; v < 256; ++v) sum += static_cast<double>(n[c][static_cast<size_t>(v)]) * std::clamp((v - lo) / static_cast<double>(hi - lo), 0.0, 1.0);
        e[c] = {lo, hi, sum / static_cast<double>(all)};
    }
    Adjustment a;
    a.type = "levels";
    if (how == AutoTone::Contrast) {  // the channels move together, so no colour changes
        a.set("black", std::min({e[0].lo, e[1].lo, e[2].lo}));
        a.set("white", std::max({e[0].hi, e[1].hi, e[2].hi}));
    } else {
        constexpr std::array names{"red.", "green.", "blue."};
        const double grey = (e[0].mean + e[1].mean + e[2].mean) / 3;
        for (size_t c = 0; c < 3; ++c) {
            const std::string of = names[c];
            a.set(of + "black", e[c].lo);
            a.set(of + "white", e[c].hi);
            // Colour also brings the three averages together, which is what takes a cast off the middle tones.
            if (how == AutoTone::Colour && e[c].mean > 0.02 && e[c].mean < 0.98 && grey > 0.02 && grey < 0.98)
                a.set(of + "gamma", std::clamp(std::log(e[c].mean) / std::log(grey), 0.4, 2.5));
        }
    }
    return applyAdjustment(a);
}

Result<void> Document::equalize() {
    const auto counted = histogram();
    if (!counted) return counted.error();
    const auto& n = counted.value();
    std::array<uint64_t, 256> all{};
    uint64_t sum = 0;
    for (const auto& c : n)
        for (size_t v = 0; v < 256; ++v) { all[v] += c[v]; sum += c[v]; }
    // Each tone goes where the middle of those that have it stands; the darkest to black and the lightest to white.
    const auto has = [](uint64_t k) { return k > 0; };
    const double first = static_cast<double>(*std::ranges::find_if(all, has)), last = static_cast<double>(*std::find_if(all.rbegin(), all.rend(), has)), ends = (first + last) / 2, room = static_cast<double>(sum) - ends;
    if (std::ranges::count_if(all, has) < 2 || room <= 0) return error("the layer is all one tone");
    std::array<float, 256> curve{};
    double run = 0;
    for (size_t v = 0; v < 256; ++v) {
        const double half = static_cast<double>(all[v]) / 2;
        curve[v] = static_cast<float>(std::clamp((run + half - first / 2) / room, 0.0, 1.0));
        run += half * 2;
    }
    return recolour(Adjuster(curve));
}

Result<void> Document::removeMatte(bool black) {
    const Layer* a = active();
    if (!a || a->kind != Kind::Pixel || m_now.onMask) return error("select a layer of pixels");
    if (a->locked) return error("\"" + a->name + "\" is locked");
    auto px = std::make_shared<Raster>(*a->pixels);
    px->edit(px->inked(), [&](const Rect& part, uint8_t* p, int stride) {
        for (int y = 0; y < part.h; ++y) {
            uint8_t* o = p + static_cast<size_t>(y) * stride;
            for (int x = 0; x < part.w; ++x, o += 4) {
                const int k = o[3];
                if (k == 0 || k == 255) continue;
                for (size_t c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(std::clamp(((o[c] - (black ? 0 : 255 - k)) * 255 + k / 2) / k, 0, 255));
            }
        }
    });
    return change(a->id, [&](Layer& l) { l.pixels = std::move(px); });
}

Result<void> Document::defringe(int width) {
    const Layer* a = active();
    if (!a || a->kind != Kind::Pixel || m_now.onMask) return error("select a layer of pixels");
    if (a->locked) return error("\"" + a->name + "\" is locked");
    width = std::clamp(width, 1, 200);
    const Rect in = a->pixels->inked();
    if (in.empty()) return error("there is nothing on this layer yet");
    const Rect r{in.x - 1, in.y - 1, in.w + 2, in.h + 2};
    std::vector<uint8_t> px = a->pixels->read(r);
    const auto w = static_cast<size_t>(r.w), n = px.size() / 4;
    // How far every pixel is from where the layer is not solid, counted in steps, up to the width.
    std::vector<int> deep(n, -1);
    std::vector<size_t> now, next;
    for (size_t i = 0; i < n; ++i) if (px[i * 4 + 3] < 255) { deep[i] = 0; now.push_back(i); }
    const auto around = [&](size_t i, auto&& fn) {
        const size_t x = i % w;
        if (x) fn(i - 1);
        if (x + 1 < w) fn(i + 1);
        if (i >= w) fn(i - w);
        if (i + w < n) fn(i + w);
    };
    for (int step = 1; step <= width && !now.empty(); ++step, now.swap(next)) {
        next.clear();
        for (const size_t i : now) around(i, [&](size_t j) { if (deep[j] < 0) { deep[j] = step; next.push_back(j); } });
    }
    // From the ones deeper than that, outwards: each edge pixel takes the colour of the nearest.
    now.clear();
    for (size_t i = 0; i < n; ++i) if (deep[i] < 0) now.push_back(i);
    if (now.empty()) return error("the layer is thinner than the edge");
    while (!now.empty()) {
        next.clear();
        for (const size_t i : now)
            around(i, [&](size_t j) {
                if (deep[j] < 0 || px[j * 4 + 3] == 0) return;
                std::copy_n(px.data() + i * 4, 3, px.data() + j * 4);
                deep[j] = -1;
                next.push_back(j);
            });
        now.swap(next);
    }
    auto out = std::make_shared<Raster>(*a->pixels);
    out->write(r, px.data());
    out->prune();
    return change(a->id, [&](Layer& l) { l.pixels = std::move(out); });
}

// ---------------------------------------------------------------- selections

Result<void> Document::growSelection(int tolerance, bool everywhere, bool allLayers) {
    if (!m_now.selection) return error("nothing is selected");
    const Layer* a = active();
    if (!allLayers && (!a || !a->pixels)) return error("the active layer has no pixels");
    const Rect r = area();
    const std::vector<uint8_t> px = allLayers ? flat(r) : a->pixels->read({r.x - a->x, r.y - a->y, r.w, r.h});
    std::vector<uint8_t> sel = m_now.selection->read(r);
    // The colours that are selected now, from the least to the most of each channel, and as far beyond as is allowed.
    std::array<int, 4> lo{255, 255, 255, 255}, hi{};
    for (size_t i = 0; i < sel.size(); ++i)
        if (sel[i] >= 128)
            for (size_t c = 0; c < 4; ++c) { lo[c] = std::min<int>(lo[c], px[i * 4 + c]); hi[c] = std::max<int>(hi[c], px[i * 4 + c]); }
    if (hi[0] < lo[0]) return error("the selection is too faint to grow");
    const auto fits = [&](size_t i) {
        for (size_t c = 0; c < 4; ++c)
            if (px[i * 4 + c] < lo[c] - tolerance || px[i * 4 + c] > hi[c] + tolerance) return false;
        return true;
    };
    if (everywhere) {
        for (size_t i = 0; i < sel.size(); ++i) if (fits(i)) sel[i] = 255;
    } else {
        std::vector<size_t> edge;
        for (size_t i = 0; i < sel.size(); ++i) if (sel[i] >= 128) edge.push_back(i);
        const auto w = static_cast<size_t>(r.w);
        const auto reach = [&](size_t i) { if (sel[i] < 128 && fits(i)) { sel[i] = 255; edge.push_back(i); } };
        while (!edge.empty()) {
            const size_t i = edge.back(), x = i % w;
            edge.pop_back();
            if (x) reach(i - 1);
            if (x + 1 < w) reach(i + 1);
            if (i >= w) reach(i - w);
            if (i + w < sel.size()) reach(i + w);
        }
    }
    Raster g(1);
    g.write(r, sel.data());
    setSelection(std::move(g));
    return {};
}

Result<void> Document::strokeSelection(float width, Colour colour, ShapeSpec::Side side) {
    const auto before = m_now.selection, last = m_lastSelection;
    if (!before) {  // round what the layer shows
        const Layer* a = active();
        if (!a) return error("no layer is selected");
        if (auto r = selectFromLayer(a->id); !r) return r;
    }
    const auto shape = m_now.selection;
    width = std::clamp(width, 1.0f, 250.0f);
    Result<void> r;
    if (side == ShapeSpec::Side::Center) r = modifySelection("border", width);
    else if (side == ShapeSpec::Side::Outside) {
        r = modifySelection("expand", width);
        if (r) setSelection(*shape, Combine::Subtract);
    } else if (modifySelection("contract", width)) {  // when nothing is left inside, the line covers all of it
        const auto inner = m_now.selection;
        m_now.selection = shape;
        setSelection(*inner, Combine::Subtract);
    } else {
        m_now.selection = shape;
    }
    if (r) r = m_now.selection ? fillWith(colour) : error("there is no room for the line");
    m_now.selection = before;
    m_lastSelection = last;
    return r;
}

} // namespace qd::photo
