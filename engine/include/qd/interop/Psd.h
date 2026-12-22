#pragma once
// Draft Core engine (EffectDraft Suite) - Adobe Photoshop (.psd / .psb) import and export.
// Implemented from Adobe's public "Photoshop File Formats Specification".
// Supported: RGB / Grayscale, 8 & 16 bit, raw / RLE (PackBits) / ZIP compression,
// pixel layers with position, opacity, visibility, blend mode, Unicode (Arabic) names,
// clipping, fill opacity, locks, pixel masks and groups, adjustment settings as the file keeps them,
// plus the flattened composite.
#include <map>
#include <string>
#include <vector>

#include "qd/image/ImageOps.h"

namespace qd::psd {

struct Layer {
    std::string name;        // UTF-8 (from the Unicode 'luni' record when present)
    int left = 0, top = 0;   // position in document pixels
    Image pixels;            // premultiplied linear RGBA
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
        uint8_t outside = 0;
        bool present = false, enabled = true, linked = true;
    } mask;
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
    bool isPsb = false;
    int lightAngle = 120, lightAltitude = 30;  // the "global light" effects may follow
    std::vector<Layer> layers;   // bottom -> top
    Image composite;             // flattened image stored in the file (may be empty)

    // Re-composite visible layers with our own compositor (bottom -> top).
    Image flatten(Color background = Color(0, 0, 0, 0)) const;
};

Result<Document> load(const std::string& path);

// Writes a layered 8-bit RGB .psd that Photoshop opens with every layer editable:
// names (Unicode / Arabic via 'luni'), position, opacity, fill, visibility, blend mode (blendKey when set), clipping,
// locks, masks, groups, adjustment blocks, RLE compression,
// plus the flattened composite (computed with flatten() when doc.composite is empty).
Result<void> save(const std::string& path, const Document& doc);

} // namespace qd::psd
