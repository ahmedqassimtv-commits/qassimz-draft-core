// The photo compositor's web module: a plain C surface over qd::photo for JavaScript. The page owns the pixels it
// puts in this module's memory (qdp_alloc / qdp_free); a picture is described once and flattened as often as needed.
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

#include "qd/photo/Compositor.h"

#if defined(__wasm__)
#define QDP_EXPORT(name) __attribute__((export_name(#name)))
#else
#define QDP_EXPORT(name) __attribute__((visibility("default")))
#endif

using namespace qd::photo;

namespace {
// Nodes arrive flat with a parent index; the tree the compositor wants is put together when flattening.
struct Entry {
    Node node;
    int parent;
};
struct Picture {
    std::vector<Entry> entries;
};
std::vector<Node> childrenOf(const Picture& p, int parent) {
    std::vector<Node> out;
    for (size_t i = 0; i < p.entries.size(); ++i) {
        if (p.entries[i].parent != parent) continue;
        out.push_back(p.entries[i].node);
        if (out.back().group) out.back().children = childrenOf(p, static_cast<int>(i));
    }
    return out;
}
bool has(const Picture* p, int i) { return p && i >= 0 && static_cast<size_t>(i) < p->entries.size(); }
} // namespace

extern "C" {
QDP_EXPORT(qdp_alloc) uint8_t* qdp_alloc(int bytes) { return bytes > 0 ? static_cast<uint8_t*>(std::malloc(static_cast<size_t>(bytes))) : nullptr; }
QDP_EXPORT(qdp_free) void qdp_free(uint8_t* p) { std::free(p); }
QDP_EXPORT(qdp_new) Picture* qdp_new() { return std::make_unique<Picture>().release(); }
QDP_EXPORT(qdp_delete) void qdp_delete(Picture* p) { std::unique_ptr<Picture>{p}; }

// parent: -1 for the top level, else the index of a group added before. Returns the new index, or -1.
QDP_EXPORT(qdp_layer) int qdp_layer(Picture* p, int parent, int group, const uint8_t* rgba, int x, int y, int w, int h, int visible,
              int clipped, float opacity, float fill, int blend) {
    if (!p || blend < 0 || blend >= static_cast<int>(Blend::Count) || w < 0 || h < 0) return -1;
    if (parent != -1 && (!has(p, parent) || !p->entries[static_cast<size_t>(parent)].node.group)) return -1;
    Node n;
    n.group = group != 0;
    n.rgba = rgba;
    n.at = {x, y, w, h};
    n.visible = visible != 0;
    n.clipped = clipped != 0;
    n.opacity = opacity;
    n.fill = fill;
    n.blend = static_cast<Blend>(blend);
    p->entries.push_back({std::move(n), parent});
    return static_cast<int>(p->entries.size()) - 1;
}

// The layers clipped to this one blend with what is below one by one, instead of as a group with it.
QDP_EXPORT(qdp_clips_apart) int qdp_clips_apart(Picture* p, int layer) {
    if (!has(p, layer)) return 0;
    p->entries[static_cast<size_t>(layer)].node.clipsBlendTogether = false;
    return 1;
}

// which: 0 the pixel mask, 1 the outline mask.
QDP_EXPORT(qdp_mask) int qdp_mask(Picture* p, int layer, int which, const uint8_t* grey, int x, int y, int w, int h, int outside, float density) {
    if (!has(p, layer) || w < 0 || h < 0) return 0;
    Node& n = p->entries[static_cast<size_t>(layer)].node;
    (which ? n.vectorMask : n.mask) = {grey, {x, y, w, h}, static_cast<uint8_t>(outside), density, true};
    return 1;
}

QDP_EXPORT(qdp_flatten) int qdp_flatten(const Picture* p, int x, int y, int w, int h, uint8_t* out) {
    if (!p || !out || w <= 0 || h <= 0) return 0;
    flatten(childrenOf(*p, -1), {x, y, w, h}, out);
    return 1;
}
}
