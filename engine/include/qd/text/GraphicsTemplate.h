#pragma once
// Draft Core engine (Qassimz Draft) - Essential Graphics style title & motion templates.
//
// A GraphicsTemplate packages a NodeGraph (built over graph, anim keyframes, and Arabic-first text)
// together with optional bundled asset references and named editable slots (text, font, color,
// size, direction, duration...). Editing slots mutates the underlying graph directly without
// needing to open MotionDraft.
#include <memory>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/core/Time.h"
#include "qd/graph/NodeGraph.h"

namespace qd {

struct TemplateAsset {
    std::string id;
    std::string kind = "image"; // "image" | "font" | "data"
    std::string path;           // relative to template file or resolved path
};

struct SlotTarget {
    std::string node;  // node name inside the template graph, or "$duration" for template duration
    std::string param; // parameter key on that node (empty for "$duration")
};

struct TemplateSlot {
    std::string id;
    std::string label;
    std::string labelAr;
    // "string" | "font" | "color" | "float" | "vec2" | "choice" | "bool" | "duration"
    std::string type = "string";
    Json defaultValue;
    float minValue = 0.0f;
    float maxValue = 0.0f;
    std::vector<std::string> choices;
    std::vector<SlotTarget> targets;
};

struct GraphicsTemplate {
    int schemaVersion = 1;
    std::string id;
    std::string name;
    std::string nameAr;
    std::string category = "Titles";
    std::string description;
    double defaultDuration = 5.0;
    int authorWidth = 1920;
    int authorHeight = 1080;
    bool rtlReady = true;
    std::vector<TemplateAsset> assets;
    std::vector<TemplateSlot> slots;
    NodeGraph graph;

    Json metadataJson() const; // metadata + slots + assets (without full graph payload)
    Json toJson() const;
    static Result<GraphicsTemplate> fromJson(const Json& j, const std::string& baseDir = {});
    static Result<GraphicsTemplate> loadFromFile(const std::string& path);
    Result<void> saveToFile(const std::string& path) const;

    // Instantiates a fresh NodeGraph with `overrides` (JSON object: slotId -> value) applied.
    // Returns the graph, effective duration (seconds), and clip templateState JSON that preserves
    // editable slots across project save/load.
    struct Instance {
        std::shared_ptr<NodeGraph> graph;
        double duration = 5.0;
        Json state; // {"id","name","nameAr","duration","slots":[...],"values":{...}}
    };
    Result<Instance> instantiate(const Json& overrides = Json::object(), double requestedDuration = 0.0,
                                 int targetWidth = 0, int targetHeight = 0) const;
};

// Built-in catalog of 10 Arabic/RTL-ready templates.
const std::vector<GraphicsTemplate>& builtinGraphicsTemplates();
const GraphicsTemplate* findBuiltinGraphicsTemplate(const std::string& id);

// Parses either a built-in template id, raw JSON text, or a path to a .json template file.
Result<GraphicsTemplate> resolveGraphicsTemplate(const std::string& idOrJsonOrPath);

// Applies slot overrides in-place to an existing template clip's graph and templateState JSON.
// If "duration" is present in overrides (and clipDuration is non-null), rescales keyframes and
// updates *clipDuration.
Result<void> applyTemplateSlots(NodeGraph& graph, Json& templateState, const Json& overrides,
                                Time* clipDuration = nullptr);

// Rescales all animated keyframe timestamps inside `graph` by `scale` (must be > 0).
void scaleGraphKeyframes(NodeGraph& graph, double scale);

} // namespace qd
