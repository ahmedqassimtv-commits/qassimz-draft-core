#pragma once
// Draft Core engine - photo editing by name. Every menu row, button and shortcut of FotoDraft is one of these
// commands with its values as JSON, on the desktop and on the web alike; a recorded action is a list of them.
//
//   run(doc, "layer.set", {"opacity": 0.5})   the active layer, one history step
//   run(doc, "layer.set", {"opacity": 0.5, "live": true})   while a slider moves: no step; the next call without it adds one
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/photo/Document.h"

namespace qd::photo {

struct CommandInfo {
    std::string_view name, label;  // the label is what the history shows
};
std::vector<CommandInfo> commands();

// When the command cannot run, the document is as it was and the error says why in words a person can use.
Result<void> run(Document& doc, std::string_view name, const Json& args = {});

// The layers, history, selection box and sizes, for panels. Layers run from the top down, as panels list them.
Json describe(const Document& doc);
// The adjustment types with their values and limits, for building panels.
Json describeAdjustments();
// "effects" of the command filter.gallery, those that are on: [{"type", its values, "on"}], and "front", "back", "seed" for all.
std::vector<Filter> filtersFromJson(const Json& j);
Json describeFilters();  // each with its values: a range and where it starts, or the choices there are

// Layers with their settings but not their pixels; `rasters` receives each distinct raster once, in the order the
// JSON numbers them. treeFromJson is given the same list back.
Json treeToJson(const State& state, std::vector<std::shared_ptr<const Raster>>& rasters);
Result<State> treeFromJson(const Json& j, const std::vector<std::shared_ptr<const Raster>>& rasters);

// A raster as bytes: its tiles, each channel packed by itself. Lossless.
std::vector<uint8_t> pack(const Raster& r);
Result<Raster> unpack(std::span<const uint8_t> bytes);

} // namespace qd::photo
