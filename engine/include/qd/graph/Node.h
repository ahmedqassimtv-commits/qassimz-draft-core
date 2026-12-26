#pragma once
#include <algorithm>
// Draft Core engine (EffectDraft Suite) - processing nodes.
// A Node is the universal unit of image processing: effects on a clip, layers in a
// composition, and filters in the photo editor are all Nodes. Clip effect stacks are
// simply chains of single-input nodes; compositions are full graphs (NodeGraph).
#include <functional>
#include <array>
#include <optional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "qd/anim/Keyframes.h"
#include "qd/core/Id.h"
#include "qd/effects/Mask.h"
#include "qd/image/Image.h"

namespace qd {

namespace gpu { class Device; class Texture; using TexturePtr = std::shared_ptr<Texture>; }

// Everything a node needs to know to produce one frame.
struct RenderContext {
    Time time;                       // local time (seconds)
    FrameRate rate;
    int width = 1920;
    int height = 1080;
    // width/height are the authoring size: the pixel space parameters are written in (sequence size for
    // generators, source size for clip effects). Images are produced at outWidth() x outHeight(), and
    // every pixel-unit parameter is multiplied by `quality` (use Node::px / pxv).
    float quality = 1.0f;            // 1 = full res; preview can render at 0.5, 0.25...
    int outWidth() const { return std::max(1, static_cast<int>(width * quality + 0.5f)); }
    int outHeight() const { return std::max(1, static_cast<int>(height * quality + 0.5f)); }
    // Pixels an effect may add past each edge of its input (a glow's spill, an expanded border), in output
    // pixels. 0 keeps every result the size of its input; the result then grows evenly on every side.
    int maxGrow = 0;
    // Named external images (e.g. "source" = the decoded clip frame).
    std::map<std::string, ConstImagePtr> externals;
    // Optional clip/sequence metadata populated by Renderer for burn-in effects (Clip Name, Timecode).
    std::string clipName;
    std::string sequenceName;
    std::string mediaFileName;
    Time sequenceTime;
    Time mediaTime;
    // How far the four edges of a layer pinned to another one, or to the frame, have been carried along: left, top, right,
    // bottom, in the pixels its settings are written in. NodeGraph::contextOf works it out.
    std::array<float, 4> pinned{};
    Time clipLength;                 // how long the clip it is drawn for lasts; 0 = not known
};

// A parameter: animatable float / vec2 / color, with UI metadata.
struct Param {
    enum class Type { Float, Vec2, Color, Choice, Bool, String };
    Type type = Type::Float;
    std::string label;
    float minValue = 0, maxValue = 1; // UI slider range (soft)
    std::vector<std::string> choices; // for Choice
    AnimatedProperty<float> f;        // Float / Choice(index) / Bool(0/1)
    AnimatedProperty<Vec2> v2;
    AnimatedProperty<Color> c;
    std::string s;                    // String (text, font family, file path): not animated
    std::string unit;                 // what its number counts, for whoever shows it: "%", "°", or nothing
    bool coded = false;               // Color: written as a picture stores it (sRGB). Without it a colour is light
    int order = 0;                    // its place among the effect's settings, as they were declared (from 1)
};

class Node {
public:
    explicit Node(std::string typeName, int inputCount);
    virtual ~Node() = default;

    ObjectId id() const { return m_id; }
    void setId(ObjectId id) { m_id = id; }
    const std::string& typeName() const { return m_type; }
    const std::string& name() const { return m_name; }
    void setName(std::string n) { m_name = std::move(n); }
    int inputCount() const { return m_inputCount; }
    bool enabled() const { return m_enabled; }
    void setEnabled(bool e) { m_enabled = e; }

    // Where in the picture this effect works; none: everywhere. Kept beside the parameters, and applied by whoever runs
    // the effect (runMasked, runMaskedGpu), so no effect has to know about them.
    std::vector<mask::Mask>& masks() { return m_masks; }
    const std::vector<mask::Mask>& masks() const { return m_masks; }

    // Produce the output image. `inputs` has inputCount() entries (may be null if unconnected).
    virtual ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> inputs) = 0;

    // Where in the frame what this node draws lies, as {left, top, right, bottom} in the authoring size's pixels; nothing
    // when it fills the frame or does not know. It lets a title be aligned by its letters.
    virtual std::optional<std::array<float, 4>> drawnBox(const RenderContext& /*ctx*/) { return std::nullopt; }

    // Where the letters it writes stand in the frame: for each code point ('\n' counted, '\r' not) and for the end of the text,
    // {the side reading comes to first: x, y of its top and of its bottom; the other side: the same}. Empty: it writes none.
    virtual std::vector<std::array<float, 8>> letterSpots(const RenderContext& /*ctx*/) { return {}; }

    // Optional GPU implementation. Nodes without one run on the CPU and the renderer
    // moves the image between GPU and CPU automatically (results are identical).
    virtual bool supportsGpu() const { return false; }
    virtual gpu::TexturePtr processGpu(gpu::Device& /*dev*/, const RenderContext& /*ctx*/,
                                       std::span<gpu::Texture* const> /*inputs*/) {
        return nullptr;
    }

    // Parameters
    Param& param(const std::string& key);
    const Param* findParam(const std::string& key) const;
    const std::map<std::string, Param>& params() const { return m_params; }
    float getFloat(const std::string& key, Time t) const;
    Vec2 getVec2(const std::string& key, Time t) const;
    Color getColor(const std::string& key, Time t) const;
    void setFloat(const std::string& key, float v) { param(key).f.set(v); }
    void setVec2(const std::string& key, Vec2 v) { param(key).v2.set(v); }
    void setColor(const std::string& key, Color v) { param(key).c.set(v); }
    std::string getString(const std::string& key) const;
    // Pixel-unit parameters scaled to the render resolution.
    float px(const std::string& key, const RenderContext& ctx) const { return getFloat(key, ctx.time) * ctx.quality; }
    Vec2 pxv(const std::string& key, const RenderContext& ctx) const { return getVec2(key, ctx.time) * ctx.quality; }
    void setString(const std::string& key, std::string v) { param(key).s = std::move(v); }

    Json toJson() const;
    void paramsFromJson(const Json& j);

protected:
    Param& addFloat(const std::string& key, std::string label, float def, float mn, float mx);
    Param& addVec2(const std::string& key, std::string label, Vec2 def);
    Param& addColor(const std::string& key, std::string label, Color def);
    Param& addChoice(const std::string& key, std::string label, std::vector<std::string> choices, int def);
    Param& addBool(const std::string& key, std::string label, bool def);
    Param& addString(const std::string& key, std::string label, std::string def);

private:
    ObjectId m_id = generateId();
    std::string m_type;
    std::string m_name;
    int m_inputCount = 0;
    bool m_enabled = true;
    Param& declared(const std::string& key);
    std::map<std::string, Param> m_params;
    std::vector<mask::Mask> m_masks;
};

// One effect of a chain on a picture, with its masks. Null: the effect had nothing to say, the picture stays.
[[nodiscard]] ImagePtr runMasked(Node& fx, const RenderContext& ctx, const ConstImagePtr& in);
// The same on the graphics card. extra: a second picture some effects take. Null: this effect has no kernel for it.
gpu::TexturePtr runMaskedGpu(gpu::Device& dev, Node& fx, const RenderContext& ctx, gpu::Texture& in, gpu::Texture* extra = nullptr);

using NodePtr = std::shared_ptr<Node>;

// Factory registry: lets project files and third-party plugins create nodes by type name.
class NodeRegistry {
public:
    using Factory = std::function<NodePtr()>;
    struct Entry {
        std::string type;        // "fx.blur.gaussian"
        std::string displayName; // shown in the Effects panel
        std::string category;    // Effects panel folder ("Blur & Sharpen", "Keying", ...)
        Factory factory;
        std::string adobeMatch;  // name of the Adobe effect this replaces (for import mapping), may be empty
        std::string kind = "video"; // video | transition | generator
    };

    static NodeRegistry& instance();
    void add(std::string type, std::string displayName, std::string category, Factory f,
             std::string adobeMatch = {}, std::string kind = "video");
    // Finds our node type for an Adobe effect name (used by .prproj/.aep importers).
    std::string typeForAdobe(const std::string& adobeName) const;
    NodePtr create(const std::string& type) const;
    const std::vector<Entry>& entries() const { return m_entries; }

private:
    NodeRegistry();
    std::vector<Entry> m_entries;
};

// Helper: create a node and load params from JSON.
NodePtr nodeFromJson(const Json& j);
// The masks of a clip's opacity: inside them the picture stays, outside it is clear. It is the last of a clip's effects,
// and does nothing while it has no mask that is on.
inline constexpr const char* kOpacityMask = "fx.opacity.mask";
bool plays(const Node& fx);  // switched on, and with something to do

} // namespace qd
