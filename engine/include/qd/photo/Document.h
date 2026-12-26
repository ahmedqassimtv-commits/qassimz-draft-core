#pragma once
// Draft Core engine - a photo document: the tree of layers, what is selected, and the history. It is what FotoDraft
// edits on the desktop (through sdk/include/qassimz/draft_photo.h) and in the browser (the same code in web/), so an
// edit, an undo or a saved file means the same thing in both.
//
// A layer holds shared, unchanging pixels (Raster); copying the tree copies pointers. The history is therefore a list
// of whole states: undo is an assignment, and nothing has to know how to reverse itself.
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/photo/Compositor.h"
#include "qd/photo/Effects.h"
#include "qd/photo/Filters.h"
#include "qd/photo/Geometry.h"
#include "qd/photo/Paint.h"
#include "qd/photo/Raster.h"
#include "qd/photo/Bend.h"
#include "qd/photo/Liquify.h"
#include "qd/photo/Raw.h"
#include "qd/photo/Type.h"

namespace qd::photo {

using LayerId = uint32_t;
enum class Kind : uint8_t { Pixel, Group, Adjustment, Text, Shape, Smart };

struct LayerMask {
    std::shared_ptr<const Raster> grey;
    int x = 0, y = 0;
    bool enabled = true, linked = true;
    float density = 1;
    float feather = 0;                  // pixels its edges are softened by, 0..1000; `grey` stays as it was painted
    const Raster* seen() const;         // `grey`, softened
    mutable std::shared_ptr<const Raster> soft, softOf;  // made when first seen, from `softOf` by `softBy`
    mutable float softBy = 0;
};

struct ShapeSpec {
    enum class Type : uint8_t { Rectangle, Ellipse, Line, Path } type = Type::Rectangle;
    float w = 0, h = 0, radius = 0;
    bool filled = true;
    Colour fill{0, 0, 0, 255}, stroke{0, 0, 0, 255};
    float strokeWidth = 0;
    enum class Side : uint8_t { Center, Inside, Outside } side = Side::Center;  // where the stroke runs
    std::vector<Contour> path;  // Path: its outline
    bool evenOdd = false;       // Path: overlaps are holes
    friend bool operator==(const ShapeSpec&, const ShapeSpec&) = default;
};

// Draws a text at `scale` with its box's top-left at (0, 0). The platform brings it: the engine's own text on the
// desktop, the page's in the browser.
using TextPainter = std::function<Result<Raster>(const TextSpec&, float scale)>;
using TextSetter = std::function<Result<TextSet>(const TextSpec&, float scale, bool outlines)>;  // where its lines and letters lie; not in the browser

struct State;
// A filter that stays a filter: the command that makes it and its values, done again whenever what is under it changes.
struct SmartFilter {
    std::string command, label;
    Json args;
    bool on = true;
    Blend blend = Blend::Normal;
    float opacity = 1;
};
// What a smart object holds. It is a document of its own that no edit of the layer touches: the layer is drawn from it, so it
// can be made small and large again, and its filters taken away. Copies of the layer share it, by `source`.
struct Smart {
    uint32_t source = 0;
    std::shared_ptr<const State> inside;
    std::shared_ptr<const Raster> look;  // `inside` as it looks, in its own pixels
    std::string file;                    // what it came from, when that was a file: only its name is shown
    std::vector<SmartFilter> filters;    // the first of them is done first
    bool filtersOn = true;
    std::shared_ptr<const Raster> mask;  // where the filters are seen; null: everywhere
    int maskX = 0, maskY = 0;
    struct Bent { Affine before; Bend by; };
    std::vector<Bent> bends;             // done to the look one after another, before the layer's own `at`
};

struct Layer {
    LayerId id = 0;
    Kind kind = Kind::Pixel;
    std::string name;
    bool visible = true, locked = false, lockAlpha = false, clipped = false, open = true;
    bool clipsTogether = true;  // what is clipped to it blends with it as a group
    Node::Knockout knockout = Node::Knockout::None;
    bool shapes = true;         // its transparency shapes what is clipped to it and its effects
    bool background = false;    // the document's Background
    std::shared_ptr<const Blending> blending;  // null: as it comes
    float opacity = 1, fill = 1;
    Blend blend = Blend::Normal;  // PassThrough for a new group
    std::shared_ptr<const Raster> pixels;  // null for groups and adjustments
    int x = 0, y = 0;                      // where the raster's (0, 0) is in the document
    std::optional<LayerMask> mask;
    std::optional<LayerMask> outline;      // a second one, from a vector outline, of a layer that has both
    std::shared_ptr<const Adjuster> adjuster;
    Adjustment adjust;
    ShapeSpec shape;
    TextSpec text;
    std::shared_ptr<const Smart> smart;
    Affine at;  // text, shapes and smart objects: from their own space to the document
    std::vector<Layer> children;  // bottom to top
    std::shared_ptr<const Effects> effects;        // null: none
    mutable std::shared_ptr<EffectCovers> covers;  // what they are drawn with, made when first drawn
};

// A line to line things up with: seen while working, never in a picture that is saved for others.
struct Guide {
    bool vertical = true;
    float at = 0;  // pixels from the left, or from the top
    friend bool operator==(const Guide&, const Guide&) = default;
};

struct State {
    int width = 0, height = 0;
    float ppi = 72;                   // pixels an inch of paper: it changes no pixel, only what the rulers and a printer say
    std::vector<Layer> layers;        // bottom to top
    std::vector<LayerId> selected;    // the last one is the active layer
    bool onMask = false;              // paint goes on the active layer's mask
    std::shared_ptr<const Raster> selection;  // null: nothing is selected, so everything may be touched
    std::vector<Guide> guides;
};

enum class ShotFrom : uint8_t { Document, Merged, Layer };  // what a snapshot holds
enum class Combine : uint8_t { New, Add, Subtract, Intersect };
enum class MaskFrom : uint8_t { White, Black, Selection, NotSelection, Transparency };
enum class TrimBy : uint8_t { Transparent, TopLeft, BottomRight };  // what counts as empty: nothing, or a corner's colour
enum class AutoTone : uint8_t { Tone, Contrast, Colour };

// What part of the document to draw, and how large.
struct View {
    double zoom = 1;       // screen pixels per document pixel
    double x = 0, y = 0;   // where the document's corner is on screen
    int width = 0, height = 0;
    int ants = -1;         // 0 and up: the selection's dashed outline, moved along by this many pixels
    float antsScale = 1;   // the dash grows with the monitor's scale
    friend bool operator==(const View&, const View&) = default;
};

class Document {
public:
    Document(int width, int height);
    explicit Document(State state, std::string label);

    const State& state() const noexcept { return m_now; }
    int width() const noexcept { return m_now.width; }
    int height() const noexcept { return m_now.height; }
    Rect area() const noexcept { return {0, 0, m_now.width, m_now.height}; }
    void setTextPainter(TextPainter painter, TextSetter setter = {}) { m_text = std::move(painter); m_set = std::move(setter); }
    Result<TextSet> textPlaces(LayerId id) const;  // in the text's own space; the layer's `at` takes it to the document
    Result<void> textToShape();                    // the selected text layer becomes a shape layer of its outlines

    // ---- the tree
    const Layer* find(LayerId id) const;
    const Layer* active() const;
    size_t layerCount() const;
    Rect bounds(LayerId id) const;  // what the layer (or a group's layers) really covers, in document pixels
    LayerId layerAt(Point p) const;  // the topmost visible one with something there; 0 = none
    LayerId add(Layer layer);       // above the active layer, or inside it when it is an open group; becomes active
    Result<void> select(std::vector<LayerId> ids, bool onMask = false);
    Result<void> remove();          // the selected layers
    Result<void> removeHidden();
    Result<void> duplicate();
    LayerId addGroup();             // an empty one
    Result<void> group();           // round the selected layers
    Result<void> ungroup();
    Result<void> place(LayerId id, LayerId parent, int index);  // parent 0: the top level; index from the bottom
    Result<void> shift(int by);     // the active layer up or down among its neighbours; +-1000 for the ends
    Result<void> mergeDown();       // the active layer into the one below, or a group into one layer
    Result<void> flattenAll();
    Result<void> mergeVisible();    // into the lowest one seen; hidden layers stay, those inside groups come out of them
    Result<void> stampVisible();    // a new layer with the picture as it looks
    Result<void> rasterize();
    void selectAllLayers();
    void selectNoLayer();
    Result<void> reverseOrder();    // the selected layers trade places
    // left | center | right | top | middle | bottom: to the selection, to each other when several, or to the page.
    Result<void> alignLayers(std::string_view how);
    // The same edges or middles evenly apart, or "horizontal" and "vertical" for even gaps. The outer two stay.
    Result<void> distributeLayers(std::string_view how);
    // Changes a layer in place. Its pixels must be replaced, never written through.
    Result<void> change(LayerId id, const std::function<void(Layer&)>& fn);
    Result<void> nudge(int dx, int dy);  // the selected layers, with their linked masks
    Result<void> addMask(MaskFrom from);
    Result<void> removeMask(bool apply);
    Result<void> setAdjustment(LayerId id, Adjustment a);
    Result<void> setText(LayerId id, const TextSpec& spec);
    Result<void> setShape(LayerId id, const ShapeSpec& spec);
    Result<void> setEffects(LayerId id, Effects effects);
    Result<void> bakeEffects();     // the active layer's effects become its pixels
    // ---- smart objects (Smart.cpp)
    Result<void> toSmart();                      // the selected layers become one
    Result<void> smartCopy();                    // a copy that holds something of its own
    Result<void> smartToLayers();
    Result<void> putInside(LayerId id, State inside, std::string file = {}, bool everyCopy = true);  // other contents, in the same place
    Result<LayerId> addSmart(State inside, std::string name, Point middle);
    static std::shared_ptr<const Raster> lookOf(const State& inside);
    bool onSmart() const;                        // a filter that is run now stays a filter
    Result<void> addSmartFilter(SmartFilter f, int at = -1);  // `at`: in place of that one, whose own settings stay
    Result<void> changeSmart(LayerId id, const std::function<Result<void>(Smart&)>& fn, int must = -1);
    void smartStage(int below) { m_stage = below; }  // what a filter's window is shown: the object under that one of its filters; -1: under all
    LayerId addAdjustment(std::string_view type);
    Result<LayerId> addText(const TextSpec& spec, Point at, bool onBaseline = false);  // onBaseline: `at` is where the first line stands
    Result<LayerId> addShape(const ShapeSpec& spec, Point at);
    LayerId addPixels(std::string name, const Rect& r, const uint8_t* rgba);
    // A picture put on a layer: seen only where that layer is (clipped to it, over what already is), or inside it when it
    // is a group. A layer with nothing in it gives no shape to be seen in, so the picture goes just above. 0 = no such layer.
    LayerId addOnto(LayerId on, std::string name, const Rect& r, const uint8_t* rgba);

    // ---- the selection (document coordinates)
    void setSelection(std::optional<Raster> grey, Combine how = Combine::New, float feather = 0);
    void invertSelection();
    Result<void> reselect();
    Result<void> modifySelection(std::string_view how, float amount);  // feather | expand | contract | smooth | border
    Result<void> selectFromLayer(LayerId id);
    Result<void> selectSimilar(Point at, int tolerance, bool contiguous, bool allLayers, Combine how);
    Result<void> growSelection(int tolerance, bool everywhere, bool allLayers);  // to the colours beside it, or all alike
    Rect selectionBox() const;

    // ---- pixels: on the active layer, or its mask when that is what is chosen
    Result<void> fillWith(Colour colour, bool keepClear = false);  // keepClear: what is transparent stays so
    Result<void> strokeSelection(float width, Colour colour, ShapeSpec::Side side);  // with none: round what the layer shows
    Result<void> autoTone(AutoTone how);
    Result<void> equalize();
    Result<void> removeMatte(bool black);   // the colour a cut-out was blended with, out of its soft edge
    Result<void> defringe(int width);       // the edge takes the colours of what lies further in
    Result<void> clearPixels();
    Result<void> bucket(Point at, int tolerance, bool contiguous, Colour colour);
    Result<void> eraseLike(Point at, int tolerance, bool contiguous, bool allLayers, float opacity);  // the Magic Eraser
    Result<void> patch(int byX, int byY, bool there);  // what is selected is mended from `by` away; there: that place from this one
    Result<void> fillLike();                           // what is selected is made again from what is round it
    Result<void> mendEyes(Point at, float pupil, float darken);  // red eyes near a point, 0..1 both
    Result<void> historySource(int snapshot, int step);  // what the History Brush brings back; the one that is not -1
    std::array<int, 2> historyFrom() const noexcept { return m_sourceAt; }
    Result<void> drawGradient(GradientKind kind, Point from, Point to, Colour a, Colour b);
    Result<void> applyAdjustment(const Adjustment& a);
    Result<void> applyFilter(const Filter& f);
    Result<void> applyFilters(std::span<const Filter> all);  // one on the other, the first of them first; one step
    Result<Rect> galleryArea();                              // of the layer, what they would change
    Result<std::vector<uint8_t>> galleryLook(std::span<const Filter> all, const Rect& part);  // a part of it as they would leave it
    // The layer developed: `made` is given its pixels, all of them, and writes those of an area inside them.
    Result<void> applyRaw(const Raw& raw);
    Result<void> applyLiquify(std::span<const LiquidStroke> strokes);
    Result<void> applyPuppet(const Puppet& p);
    Result<void> applyPlanes(std::span<const Slab> planes);
    const std::shared_ptr<const Net>& net() const noexcept { return m_net; }  // the one the last of those two went through, for showing it
    // For a filter plug-in: this layer as large as the document, what is chosen of it (empty: all), where it may change.
    struct Whole { int w = 0, h = 0; std::vector<uint8_t> rgba, selection; Rect may; };
    Result<Whole> wholeLayer();
    Result<void> applyWhole(const std::vector<uint8_t>& rgba, const Rect& may);
    Result<RawSource> rawSource();  // the pixels it would start from
    Result<void> applySharpen(float radius, float amount);
    // The selected pixels of the active layer, or of the picture as it looks: straight RGBA for `at`, for a clipboard.
    Result<std::vector<uint8_t>> copyPixels(bool merged, Rect& at) const;
    Result<void> liftSelection(bool cut);  // the selected pixels as a layer of their own
    // A stroke from down to up. Clone copies from `cloneFrom` further away (an offset).
    Result<void> strokeBegin(Ink ink, const Brush& brush, Colour colour, Point at, const Pen& pen = {}, Point cloneFrom = {});
    void strokeTo(Point at, const Pen& pen = {});
    void strokeHold();  // the pen stands still; paint may go on coming
    bool strokeEnd();  // false when nothing was painted
    bool stroking() const noexcept { return m_stroke != nullptr; }

    // ---- moving pixels: every call starts again from the picture as it was at begin
    // Of a layer of pixels only what is selected is moved. Copy: it stays where it was as well. Selection: only the
    // selection itself is moved, and no pixel.
    enum class Moves : uint8_t { Picture, Copy, Selection };
    Result<void> transformBegin(Moves what = Moves::Picture);
    Result<void> transformTo(const Affine& m);
    Result<void> transformBend(const Bend& b);  // its box is the one below when it has none
    const Rect& transformBox() const noexcept { return m_moving; }  // what is being moved, as it was
    void transformEnd(bool keep);
    bool transforming() const noexcept { return m_before.has_value(); }

    // ---- the whole picture
    // fill: where the page grows past the lowest layer, that layer goes on in this colour.
    Result<void> crop(Rect r, bool deleteOutside, std::optional<Colour> fill = {});
    Result<void> trim(TrimBy by, bool top, bool bottom, bool left, bool right);
    Result<void> revealAll();       // the page grows to all there is on the layers
    Result<void> turnBy(double degrees);  // clockwise; the page grows to hold it
    Result<void> resizeCanvas(int w, int h, float anchorX, float anchorY, std::optional<Colour> fill = {});  // anchors 0..1
    Result<void> resizeImage(int w, int h, Resample how = Resample::Automatic, bool scaleEffects = true);
    Result<void> turn(int quarters);
    Result<void> flip(bool horizontal);

    // ---- guides
    static constexpr size_t kGuides = 1000;
    Result<void> addGuide(Guide g);
    Result<void> moveGuide(size_t index, float at);
    Result<void> removeGuide(size_t index);
    void clearGuides() { m_now.guides.clear(); }
    struct GuideLayout { int columns = 0, rows = 0; float gutterX = 0, gutterY = 0, left = 0, top = 0, right = 0, bottom = 0; bool margins = false, clear = true; };
    Result<void> layOutGuides(const GuideLayout& g);

    // ---- history
    // Snapshots stay while the document is open, however many steps are taken after them. The first is the document as it
    // was opened.
    Result<void> takeSnapshot(std::string name, ShotFrom from);
    Result<void> toSnapshot(size_t index);  // the document looks as it did then
    Result<void> nameSnapshot(size_t index, std::string name);
    Result<void> dropSnapshot(size_t index);
    std::vector<std::string> snapshots() const;
    const State& opened() const noexcept { return m_opened; }
    void clearHistory();             // the document stays as it is, and only that is kept
    Result<void> dropStep();         // the step the document is at, and those after it
    void commit(std::string label);
    bool undo();
    bool redo();
    bool goTo(size_t index);
    // The document as it is now, history aside: a command that fails half way puts it back.
    using Checkpoint = State;
    Checkpoint checkpoint() const { return m_now; }
    void restore(const Checkpoint& c);
    size_t historyIndex() const noexcept { return m_at; }
    std::vector<std::string> historyLabels() const;
    size_t savedIndex() const noexcept { return m_saved; }
    void markSaved() noexcept { m_saved = m_at; }
    void markSavedAt(size_t index) noexcept { if (index < m_history.size()) m_saved = index; }  // a save that ran beside the work
    void setHistoryLimit(size_t steps);  // 1 to 1000; the oldest go first
    void setResolution(float ppi);
    void restart();                      // the document as it is now is where its history begins
    bool dirty() const noexcept { return m_at != m_saved; }
    static constexpr size_t kHistory = 50;  // unless setHistoryLimit says another number

    // ---- pictures of it
    std::vector<uint8_t> flat(const Rect& r) const;  // straight RGBA over transparent
    // Straight RGBA, view.width * view.height: the picture over the checkerboard, clear outside the document.
    // With `again`, `rgba` still holds what the last draw left: only what changed since is written, when the view and the
    // selection are the same. Returns the part written, in screen pixels.
    Rect draw(const View& view, uint8_t* rgba, bool again = false);
    // The layer (or, with `mask`, its mask) fitted into w * h, over the checkerboard.
    // mask 2: the one its smart filters are seen through.
    void thumbnail(LayerId id, int mask, int w, int h, uint8_t* rgba) const;

private:
    struct Entry {
        std::string label;
        State state;
    };
    struct Target;  // where paint goes

    Layer* findNow(LayerId id);
    Result<Target> target();
    Result<Target> source();             // to look at and not to write: a smart object is one too
    Result<void> repaintSmart(Layer& layer, bool filters = true, int must = -1);  // `must`: the filter that has to be done, or it is an error
    Result<Raster> smartDone(const Raster& from, const Smart& s, size_t count, int must = -1) const;
    Rect inkOf(const Target& t) const;
    Result<Rect> filterBox(const Target& t, std::span<const Filter> all) const;
    std::vector<uint8_t> filtered(const Target& t, std::span<const Filter> all, const Rect& whole, const Rect& part) const;
    void putFiltered(Target& t, const Rect& r, const std::vector<uint8_t>& out);  // inside the selection, as it covers
    Result<void> recolour(const Adjuster& run);  // the active layer's pixels, inside the selection
    Result<std::array<std::array<uint64_t, 256>, 3>> histogram() const;
    std::vector<LayerId> tops() const;  // the selected layers without those inside another selected one
    Result<void> repaint(Layer& layer);  // text and shapes from their description
    void transformAll(std::vector<Layer>& layers, const Affine& m);
    void moveLayer(Layer& layer, const Affine& m);
    void bendLayer(Layer& layer, const Bend& b);
    Rect round(const Rect& r) const;  // as far from the page as a bent picture may go
    Result<void> throughOwnNet(const std::function<Result<Net>(const Raster&, int, int)>& make);
    Result<void> movePart(const std::function<Raster(const Raster&, int, int)>& moved);
    void touch(const Rect& r);
    void touchAll();
    std::vector<Layer*> chainTo(LayerId id);  // from the top level down to the layer
    std::string freeName(std::string_view stem) const;

    State m_now;
    int m_stage = -1;
    std::vector<LayerId> m_unfiltered;  // smart objects that wait for the end of a transform to have their filters again
    std::vector<Entry> m_history;
    std::vector<Entry> m_shots;
    State m_opened;
    std::optional<State> m_source;      // null: as it was opened
    std::array<int, 2> m_sourceAt{0, -1};
    size_t m_at = 0, m_saved = 0, m_limit = kHistory;
    LayerId m_nextId = 1;
    std::shared_ptr<const Raster> m_lastSelection;
    Resample m_resample = Resample::Automatic;  // while the picture changes size
    TextPainter m_text;
    TextSetter m_set;

    std::unique_ptr<Stroke> m_stroke;
    void strokeGrew(const Rect& r);
    Rect m_strokeBox;
    std::optional<State> m_before;  // while transforming
    Moves m_moves = Moves::Picture;
    Rect m_moving;
    struct Part { LayerId id = 0; Raster cut{4}, rest{4}; };
    std::optional<Part> m_part;  // what is selected of a layer, and what stays, in the document's places
    mutable std::shared_ptr<const Net> m_net;  // smart filters are done where nothing else changes

    struct ViewTile {
        std::vector<uint8_t> pixels;
        Rect stale;  // of the tile: to be flattened again
    };
    std::map<std::array<int, 3>, ViewTile> m_view;  // (level, ty, tx): what is on screen, already flattened
    struct Seen {  // the last draw, and what changed after it
        View view;
        int width = 0, height = 0;
        std::shared_ptr<const Raster> selection;
        Rect changed;     // document pixels
        bool all = true;  // everything did
    } m_seen;
};

// The compositor's nodes for a tree. They point into `layers`, which must outlive them.
std::vector<Node> nodesOf(const std::vector<Layer>& layers, int level = 0);
Raster shapePixels(const ShapeSpec& s, const Affine& at);

} // namespace qd::photo
