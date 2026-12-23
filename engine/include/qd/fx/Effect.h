#pragma once
// Draft Core engine (EffectDraft Suite) - the effect contract.
//
// Two passes, the shape a host needs to render part of a frame (the same shape Adobe's SmartFX effects answer to):
//
//   preRender  the host says which rect it wants filled and at what bit depth. The effect answers with the source
//              rect it will read, the rect it will fill - which may be smaller than the one it was asked for - and
//              how much of the frame its output depends on.
//   render     the host hands over exactly what preRender asked for, and the effect fills exactly the rect it
//              declared. Nothing else is read, nothing else is written.
//
// Two consequences belong to the contract rather than to one effect:
//
//   - The content dependency is a property of the effect, not of the request. A host caches decoded frames and
//     analysis against it, so an effect that answered "this rect" once and "the whole frame" the next time would
//     hand that cache a stale answer. preRender returns the same dependency for every request.
//   - The output rect may be smaller than the requested rect. A host that needs the rest asks again; it never
//     assumes the effect covered what it asked for.
//   - A host may pre-render without ever rendering (it may only want the bounds). An effect must not hold state
//     that assumes the second pass follows, and must not leak the input it declared if it never comes.
//
// Errors are qd::Result and qd::Error, the engine's one error type. Nothing throws across this boundary.
//
// Ownership: a frame lease closes itself. The host hands out a lease, the effect returns it when it goes out of
// scope, and the host never has to remember to release anything an effect asked for. An effect that throws or
// returns early still gives the frame back.
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "qd/core/Result.h"
#include "qd/image/Image.h"

namespace qd::fx {

// A rectangle in frame pixels. A source rect always lies inside the frame; an output extent may start outside it,
// which is how an effect says it draws past the edge.
struct PixelRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    [[nodiscard]] constexpr bool empty() const { return width <= 0 || height <= 0; }
    [[nodiscard]] constexpr int right() const { return x + width; }
    [[nodiscard]] constexpr int bottom() const { return y + height; }
};

[[nodiscard]] PixelRect intersect(const PixelRect& a, const PixelRect& b);
[[nodiscard]] bool contains(const PixelRect& outer, const PixelRect& inner);
[[nodiscard]] bool sameRect(const PixelRect& a, const PixelRect& b);

// How much of the frame an effect's output depends on.
enum class ContentDependency {
    None,           // no pixel: a solid colour or a generated element
    RequestedRect,  // only the pixels inside the rect the effect declared as its input
    WholeFrame,     // any pixel anywhere in the frame can change the output
};

// A second input at another time: one offset, no history. The host holds the frame at that offset for this render
// only - it is not asked to keep a ring buffer or to cache anything - and an effect that wants the previous frame
// says so here rather than reaching into the host's timeline.
struct TemporalInput {
    bool requested = false;
    double timeOffsetSeconds = 0.0;  // negative is earlier; one frame at 25 fps is -0.04
};

struct PreRenderRequest {
    PixelRect requested{};  // the rect the host wants filled
    PixelRect frame{};      // the frame's bounds, origin at 0,0
    int bitDepth = 32;      // 8, 16 or 32 (float); the engine works in 32
    double time = 0.0;
};

struct PreRenderAnswer {
    PixelRect input{};   // the source pixels render will read, inside the frame
    PixelRect output{};  // the rect render will fill, possibly smaller than the requested one
    ContentDependency dependency = ContentDependency::RequestedRect;
    TemporalInput temporal{};
    // Why the input is what it is, when it is bigger than the output. Shown in the host's log, never parsed.
    std::string note;
};

// How the host draws a parameter. Four kinds, because four is what the effects we have actually need: everything
// Linear declares is a slider, a colour, a popup or a checkbox. Angle, point, layer, button and group parameters,
// and the whole custom-UI event model, are deliberately absent - they would be an interface built for a UI nobody
// has written yet.
enum class ParameterControl {
    Slider,    // one value between minimum and maximum
    Checkbox,  // 0 or 1
    Popup,     // the index of one entry in `choices`
    Colour,    // four values: red, green, blue, alpha, each 0..1
};

// One parameter the host draws and stores. A host that does not know the id still shows it by name.
struct EffectParameter {
    std::string id;
    std::string name;
    std::string units;
    ParameterControl control = ParameterControl::Slider;
    // How many values this parameter consumes in RenderRequest::parameters, in order. A colour is four; everything
    // else is one. A host that stores parameters as a flat array does not have to know the kinds to pass them on.
    int components = 1;
    double minimum = 0.0;
    double maximum = 1.0;
    double defaultValue = 0.0;
    std::vector<std::string> choices;  // Popup only
};

struct EffectDescriptor {
    std::string id;        // "fx.linear.overlay": the effect's stable identity in projects
    std::string name;      // display name
    std::string category;  // Effects panel group
    std::string version;
    std::vector<EffectParameter> parameters;  // in the order render receives their values
};

// The host's handle on one rect of pixels. The release hook is called exactly once, by the destructor, whether the
// effect finished, returned an error or unwound through an exception.
class FrameLease {
public:
    using Release = void (*)(void* user);

    FrameLease() = default;
    FrameLease(Image* image, const PixelRect& rect, bool writable, Release release, void* user) noexcept;
    ~FrameLease();
    FrameLease(const FrameLease&) = delete;
    FrameLease& operator=(const FrameLease&) = delete;
    FrameLease(FrameLease&& other) noexcept;
    FrameLease& operator=(FrameLease&& other) noexcept;

    [[nodiscard]] bool valid() const noexcept { return m_image != nullptr && !m_rect.empty(); }
    [[nodiscard]] bool writable() const noexcept { return m_writable; }
    [[nodiscard]] const PixelRect& rect() const noexcept { return m_rect; }
    [[nodiscard]] Image* image() const noexcept { return m_image; }
    void release() noexcept;

private:
    Image* m_image = nullptr;
    PixelRect m_rect{};
    bool m_writable = false;
    Release m_release = nullptr;
    void* m_user = nullptr;
};

// A read lease. Coordinates are local to the rect: (0,0) is its top-left.
class SourceFrame {
public:
    SourceFrame() = default;
    explicit SourceFrame(FrameLease lease) noexcept : m_lease(std::move(lease)) {}
    [[nodiscard]] bool valid() const noexcept { return m_lease.valid(); }
    [[nodiscard]] int width() const noexcept { return m_lease.rect().width; }
    [[nodiscard]] int height() const noexcept { return m_lease.rect().height; }
    [[nodiscard]] const PixelRect& rect() const noexcept { return m_lease.rect(); }
    // Premultiplied linear RGBA, as the engine keeps it.
    [[nodiscard]] Color at(int x, int y) const;

private:
    FrameLease m_lease;
};

// A write lease. The target arrives holding the source pixels of the same rect, so an effect that draws over them
// writes only what changes.
class TargetFrame {
public:
    TargetFrame() = default;
    explicit TargetFrame(FrameLease lease) noexcept : m_lease(std::move(lease)) {}
    [[nodiscard]] bool valid() const noexcept { return m_lease.valid() && m_lease.writable(); }
    [[nodiscard]] int width() const noexcept { return m_lease.rect().width; }
    [[nodiscard]] int height() const noexcept { return m_lease.rect().height; }
    [[nodiscard]] const PixelRect& rect() const noexcept { return m_lease.rect(); }
    [[nodiscard]] Color at(int x, int y) const;
    void set(int x, int y, Color value) const;

private:
    FrameLease m_lease;
};

struct RenderRequest {
    SourceFrame source;
    // Present only when the pre-render asked for it: the frame at the declared offset, same rect as source.
    SourceFrame previous;
    TargetFrame target;
    double time = 0.0;
    // One value per EffectDescriptor::parameters entry, in that order.
    const double* parameters = nullptr;
    std::size_t parameterCount = 0;
};

class Effect {
public:
    virtual ~Effect() = default;
    [[nodiscard]] virtual EffectDescriptor describe() const = 0;
    [[nodiscard]] virtual Result<PreRenderAnswer> preRender(const PreRenderRequest& request) const = 0;
    virtual Result<void> render(const RenderRequest& request) = 0;
};

using EffectPtr = std::unique_ptr<Effect>;

// ---------------------------------------------------------------- installation
//
// An effect is a folder: <effects>/<id>/effect.json plus the module the manifest names beside it. No server, no
// account, nothing downloaded: copying the folder in is the install, deleting it is the uninstall. The manifest is
// read and validated before anything in the folder is executed, so a broken manifest refuses the effect without
// running its code.
struct EffectManifest {
    std::string id;
    std::string name;
    std::string version;
    std::string category;
    std::string library;  // the shared module's file name, in the same folder
    std::vector<EffectParameter> parameters;
};

inline constexpr const char* kEffectManifestFile = "effect.json";

[[nodiscard]] Result<EffectManifest> parseEffectManifest(std::string_view json);
// Reads <folder>/effect.json. A missing or invalid manifest is an error, never a partially accepted effect.
[[nodiscard]] Result<EffectManifest> readEffectManifest(const std::string& folder);

// What a scan of the effect folders found: the manifests it accepted, and the ones it refused with the reason. A
// refused effect is listed, never fatal - one broken folder must not stop the program or hide the others.
struct EffectScan {
    struct Accepted {
        EffectManifest manifest;
        std::string folder;  // where it was read from, so the host can say which copy is in use
    };
    struct Refused {
        std::string path;
        std::string reason;
    };
    std::vector<Accepted> accepted;
    std::vector<Refused> refused;
};

// Reads <folder>/<id>/effect.json for every folder under each given folder. The user's folder is read first and the
// program's own second: an id the user installed wins over the same id shipped with the program, because copying the
// folder in is the install. A folder that does not exist is not an error - a machine with no user effects is normal.
[[nodiscard]] EffectScan scanEffectFolders(const std::string& userFolder, const std::string& shippedFolder);

} // namespace qd::fx
