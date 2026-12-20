#pragma once
// Draft Core engine (EffectDraft Space) - Adobe Photoshop (.psd / .psb) import and export.
// Implemented from Adobe's public "Photoshop File Formats Specification".
// Supported: RGB / Grayscale, 8 & 16 bit, raw / RLE (PackBits) / ZIP compression,
// pixel layers with position, opacity, visibility, blend mode, Unicode (Arabic) names,
// plus the flattened composite. Groups are flattened into their children for now.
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
};

struct Document {
    int width = 0, height = 0;
    int depth = 8;
    bool isPsb = false;
    std::vector<Layer> layers;   // bottom -> top
    Image composite;             // flattened image stored in the file (may be empty)

    // Re-composite visible layers with our own compositor (bottom -> top).
    Image flatten(Color background = Color(0, 0, 0, 0)) const;
};

Result<Document> load(const std::string& path);

// Writes a layered 8-bit RGB .psd that Photoshop opens with every layer editable:
// names (Unicode / Arabic via 'luni'), position, opacity, visibility, blend mode, RLE compression,
// plus the flattened composite (computed with flatten() when doc.composite is empty).
Result<void> save(const std::string& path, const Document& doc);

} // namespace qd::psd
