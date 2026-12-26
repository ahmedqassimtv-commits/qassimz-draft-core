#pragma once
// Draft Core engine (EffectDraft Suite) - Adobe Photoshop (.psd / .psb) import and export.
// Implemented from Adobe's public "Photoshop File Formats Specification".
// Supported: RGB / Grayscale, 8 & 16 bit, raw / RLE (PackBits) / ZIP compression,
// pixel layers with position, opacity, visibility, blend mode, Unicode (Arabic) names,
// clipping, fill opacity, locks, pixel masks and groups, adjustment settings as the file keeps them,
// plus the flattened composite.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "qd/image/ImageOps.h"

namespace qd::psd {

// Rows of a picture as straight 8-bit samples, `rows` of them from row `y`, packed: RGBA for a layer or the composite,
// grey for a mask. It lets a picture pass between a file and tiles a few rows at a time, with no whole copy of it.
using Rows = std::function<bool(int y, int rows, uint8_t* samples)>;

struct Layer {
    std::string name;        // UTF-8 (from the Unicode 'luni' record when present)
    int left = 0, top = 0;   // position in document pixels
    Image pixels;            // premultiplied linear RGBA
    // For save(), instead of `pixels`: width x height read through `rows`, from several threads and in any order.
    int width = 0, height = 0;
    Rows rows;
    float opacity = 1.0f;
    BlendMode blend = BlendMode::Normal;
    std::string blendKey;    // original Photoshop key, e.g. "norm", "mul ", "lddg"
    bool visible = true;
    bool isGroupMarker = false;
    // A group is a run of records: End (its floor), its layers, then Open or Closed with the group's own settings.
    enum class Group : uint8_t { None, End, Open, Closed } group = Group::None;
    bool clipped = false;    // clipped to the first unclipped layer below
    bool clipsTogether = true;  // the layers clipped to this one blend with it as a group ("clbl")
    float fill = 1.0f;       // "Fill": the pixels' own opacity
    bool lockAlpha = false, locked = false;
    struct Mask {
        int left = 0, top = 0, width = 0, height = 0;
        std::vector<uint8_t> grey;  // width * height; outside it the mask is `outside`
        Rows rows;                  // for save(), instead of `grey`
        uint8_t outside = 0;
        bool present = false, enabled = true, linked = true;
        float density = 1, feather = 0;              // of the painted mask
        float outlineDensity = 1, outlineFeather = 0;  // of the layer's outline as a mask
    } mask;
    enum class Knockout : uint8_t { None, Shallow, Deep } knockout = Knockout::None;
    bool shapes = true;      // its transparency shapes what is clipped to it and its effects ("tsly")
    bool background = false; // the document's Background
    // "Blend If": of the grey and each channel, four levels of the layer's own and four of what is under it.
    std::array<std::array<uint8_t, 8>, 4> ranges{{{0, 0, 255, 255, 0, 0, 255, 255}, {0, 0, 255, 255, 0, 0, 255, 255}, {0, 0, 255, 255, 0, 0, 255, 255}, {0, 0, 255, 255, 0, 0, 255, 255}}};
    std::array<bool, 3> channels{true, true, true};  // the ones it changes
    // Blocks kept as the file holds them, for whoever understands them: "SoCo" (a solid colour), "GdFl" and
    // "PtFl" (a gradient, a pattern), "vmsk" / "vsms" (an
    // outline), "vstk" and "vscg" (a shape's stroke and its paint), "lfx2", "lmfx" and "lfxs" (layer effects: one of a
    // kind, several, a group's), "infx" (whether the inner ones blend with the layer first). save() writes these four and
    // none of the others.
    std::map<std::string, std::vector<uint8_t>> blocks;
    std::string adjustKey;           // "levl", "curv", "nvrt"...: the layer changes colours and has no pixels
    std::vector<uint8_t> adjustData; // that block, as the file holds it
};

struct Document {
    int width = 0, height = 0;
    int depth = 8;
    float ppi = 72;              // image resource 1005
    struct Guide { bool vertical = true; float at = 0; };
    std::vector<Guide> guides;   // image resource 1032
    bool isPsb = false;
    int lightAngle = 120, lightAltitude = 30;  // the "global light" effects may follow
    struct Pattern { std::string id, name; int width = 0, height = 0; std::vector<uint8_t> rgba; };
    std::vector<Pattern> patterns;  // what its layers repeat, straight RGBA
    std::vector<Layer> layers;   // bottom -> top
    Image composite;             // flattened image stored in the file (may be empty)
    Rows compositeRows;          // for save(), instead of `composite`

    // Re-composite visible layers with our own compositor (bottom -> top).
    Image flatten(Color background = Color(0, 0, 0, 0)) const;
};

Result<Document> load(const std::string& path);

// Patterns as the end of a .psd, and a .abr, hold them, one after another; and written the same way.
std::vector<Document::Pattern> readPatterns(std::span<const uint8_t> bytes);
std::vector<uint8_t> writePatterns(std::span<const Document::Pattern> patterns);

// The same reader with the pictures handed over instead of kept: each is called once with what the document says so
// far, and reads the rows from the first on, in order. False from it, or from `rows`, ends the load with an error; one
// that reads nothing leaves its picture undecoded. The layers are in `doc.layers` by then, without their pixels.
struct Receiver {
    std::function<bool(const Document& doc, size_t layer, int width, int height, const Rows& rows)> layer;
    std::function<bool(const Document& doc, size_t layer, const Rows& rows)> mask;  // sizes in the layer's mask
    std::function<bool(const Document& doc, const Rows& rows)> composite;
};
Result<Document> load(const std::string& path, const Receiver& to);

// Writes a layered 8-bit RGB .psd that Photoshop opens with every layer editable:
// names (Unicode / Arabic via 'luni'), position, opacity, fill, visibility, blend mode (blendKey when set), clipping,
// locks, masks, groups, adjustment blocks, RLE compression,
// plus the flattened composite (computed with flatten() when doc.composite is empty). What is packed is held up to a
// limit and packed again past it, so the memory taken does not grow with the document. Over 2 GB is refused: .psd ends there.
constexpr size_t kPackedInMemory = size_t{256} << 20;  // of the layers and masks; the composite is besides
Result<void> save(const std::string& path, const Document& doc, size_t packedInMemory = kPackedInMemory);

} // namespace qd::psd
