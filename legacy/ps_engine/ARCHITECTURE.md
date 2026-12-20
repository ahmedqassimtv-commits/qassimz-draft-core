# FotoDraft architecture direction

This is a direction document, not a description of the current build. Every claim about today's code names the file it comes from, and each decision says what changes in that file.

## Where the code is today

The engine is 19 modules under `src/`, built into one static library by `CMakeLists.txt`, with `src/tests/test_suite.cpp` as a single assert-based binary.

**Canvas.** `src/canvas/tiled_canvas.cpp` holds pixels as 256x256 tiles in a sparse map of RGBA floats, one hash lookup per pixel read or write, with bilinear sampling, resize, crop and 8/16-bit conversion. There is no per-tile version. The only change signal anywhere is `Document::dirty()`, one bool for the whole document.

**Document and layers.** `src/document/document.cpp` owns the spec (size, resolution, colour mode, bit depth, working profile), the layer stack, the viewport, guides, grid and metadata, and does resize and crop by walking layer pixels. `src/layers/layer_engine.cpp` defines a `Layer` (pixels, mask, smart object, adjustment, text data) and a `LayerStack` kept in a `std::deque` for reference stability, with add, delete, duplicate, reorder, link and translate.

**Compositing.** `src/compositing/compositor.cpp` is the only place layers become an image. `compositeDocument` walks the stack in order and, for each layer, every pixel of the document, blending with the per-channel functions in the same file. Adjustment layers read the output buffer built so far. A clipping layer reads the raw pixels of the layer directly below it.

**Filters.** `src/filters/filter_engine.cpp` is eight static functions (blur, motion blur, unsharp mask, high pass, surface blur, median, noise, liquify push). Each takes a canvas and returns a new one, allocating full-size intermediates, with nested loops over pixels. A filter result only becomes document data by being written into layer pixels.

**Cache.** `src/cache/tile_cache.cpp` is a byte-budgeted LRU keyed by layer id and tile coordinates, with optional spill to disk. The compositor and the filters do not use it.

**Colour.** `src/color/color_engine.cpp` has the transfer functions, Lab and CMYK conversion, profile conversion and a gamut test. `DocumentSpec` carries a working profile. No render path calls the transfer functions or the profile conversion; the only callers are the tests. The pipeline uses the 8-bit packing helpers and nothing else from that file.

**History.** `src/history/history_engine.cpp` keeps a vector of `HistoryState`, each holding a label and a full `Document` copy, capped at 50. Undo and redo assign a copy back over the live document.

**UI state.** `src/ui/ui_state.cpp` holds the workspace name, the panel list with geometry, and the active tool. It has no link to the document and no way to notify anything.

**Application.** `src/application/app_engine.cpp` keeps sessions of `{Document, HistoryEngine, recovery path}`, plus the UI controller, the plugin host and the GPU backend. Autosave writes through the format codec.

**Format and IO.** `src/formats/psd_codec.cpp` reads and writes the layered document format, layer records and PackBits rows included; its writer composes the document for the merged image. `src/import/image_import.cpp` and `src/export/image_export.cpp` are thin: PPM in, PPM, BMP and the layered format out, with the exporters calling `compositeDocument` and then converting to 8-bit.

**Selection, brush, typography.** `src/selection/selection_engine.cpp` keeps a float selection plane with rect, ellipse, polygon and wand selection plus feather, expand, contract and border. `src/brush/brush_engine.cpp` stamps a stroke into a target canvas, optionally through a selection mask. `src/typography/typography_engine.cpp` handles UTF-8 and Arabic shaping with bidirectional ordering and returns glyph runs; it does not rasterise, so a text layer reaches the compositor as whatever pixels it holds.

**GPU and plugins.** `src/gpu/gpu_backend.cpp` can split a 2D loop across up to eight threads and probes a Direct3D 12 device when the build option is on, but no caller dispatches through it. `src/plugins/plugin_api.cpp` holds manifests, permissions and an `onExecute(Document&)` callback with exception isolation.

Three things follow from that shape, and the rest of this document is about them. Work is ordered by a fixed traversal rather than by data dependency. Colour is unmanaged in practice. State is mutable and copied.

## Decision 1: render as a dependency graph, not a linear chain

**Rationale.** Every call to `compositeDocument` redoes every layer over every pixel, because nothing records what a change affects. An adjustment layer's result depends on its position in the traversal rather than on a declared input, and its input is a mutable accumulator rather than a named surface. Filter output is thrown away unless a caller writes it into layer pixels, so the same filter over the same unchanged layer is recomputed on demand. `TileCache` exists with the right key shape and sits unused, because there is no revision that says when a cached tile is stale.

**Target.** Passes with declared inputs and outputs. A change to a layer's pixels invalidates that layer's passes and every pass downstream of them, and nothing else recomputes.

**What changes.**

- `TiledCanvas` gains a revision counter per tile and a canvas revision. `setPixel` bumps the tile it touched. This is additive and breaks no caller.
- `Layer` gains a revision, bumped by any change to pixels, mask, offset, opacity, blend mode or visibility, and a stable pass id.
- `compositor.cpp` splits `compositeDocument` into two pass kinds. A *content* pass per layer produces that layer's own surface from pixels, offset, mask and clipping source. A *merge* pass per layer takes the surface below and the layer content and produces the next surface. Adjustment layers become merge passes that take the composite below as an explicit input instead of reading a mutable accumulator. Each pass caches its output under the revisions of its inputs.
- `TileCache` becomes the storage for pass outputs, keyed by pass id, tile and input revisions. Its `invalidateLayer` already expresses the invalidation rule.
- Filters stay pure functions. A filter applied to a layer becomes a pass whose key includes the filter parameters and the source revision, which is what makes a filter result reusable instead of recomputed at every composite.
- `export` and `psd_codec` ask the graph for the merged output instead of calling `compositeDocument`.

**What stays linear on purpose.** Layer order, the order of adjustment passes, the clipping rule to the layer directly below, and a single-threaded merge until measurement says otherwise. The graph is here for invalidation first. Parallel evaluation comes later, on top of the same pass boundaries.

## Decision 2: colour management as its own layer

**Rationale.** Today `WorkingProfile` is a field nobody reads. Values arrive from import as they were stored, blend and adjustment maths run on those values, and export writes them out unchanged. The meaning of a pixel therefore depends on which file it came from, and any composite that mixes two layers may be mixing values with different meanings. There is no single place that could tell you what a pixel value represents.

**Target.** One working space per document, linear. Explicit transforms at defined boundaries: import, the point where a layer's content enters compositing, and export. No colour maths inside filters.

**Where the boundary sits.**

- **Import.** `src/import/image_import.cpp` and the read path of `src/formats/psd_codec.cpp` convert to working space once, and record the source profile on the layer or document instead of leaving it implicit in the numbers.
- **Compositing.** `src/compositing/compositor.cpp` assumes working space. Where a layer's content is in another space, the transform happens in the content pass that brings it in, never inside the blend functions.
- **Export.** `src/export/image_export.cpp` and the write path of the codec convert once from working space to the output profile and bit depth. `TiledCanvas::toRGBA8` and `toRGBA16` stay container operations; conversion happens before them.

**What moves.** Transfer functions, matrices and the gamut test stay in `src/color/color_engine.cpp` and become the only code that knows about them, reached from the three boundaries and nowhere else. `DocumentSpec` gains a separate output profile so the working profile and the delivery profile stop sharing one field. Adjustment maths that currently assumes display-encoded values, brightness contrast around 0.5 and exposure with a power curve, has to be restated against working space.

**Consequence to accept.** Blend and adjustment results will change once the maths moves to linear. That is the point of the decision, and it needs a test that pins a handful of known values so the change is a reviewed decision rather than a surprise.

## Decision 3: application state as a single reactive source of truth

**Rationale.** The document is mutable and every edit happens in place. History is a vector of full document copies, and a `Document` copy takes every tile of every layer, so fifty states means fifty copies of the document's pixels, which is why the cap is a small number and why raising it is not an option. `UiStateController` sits beside the document with no connection to it: a workspace switch and a layer edit are different kinds of event, one undoable and one not, and no view can be derived from either without polling.

**Target.** One state model per open document, covering the layer tree, selection, viewport, tool settings and UI layout. Changes are transitions applied to that state. Views derive from it and are notified. Undo and redo are the inverse of a transition, not a parallel stack of snapshots.

**What changes.**

- `src/history/history_engine.cpp`: `HistoryState` holds a transition record (what changed, before and after, affected ids) rather than a `Document` copy. `pushState` takes a transition, `undo` applies its inverse, `redo` reapplies it. Named snapshots remain, as an explicit bounded feature rather than the mechanism behind undo.
- Pixel data is shared, not copied. Once a tile value is immutable, a transition that touches one tile retains that tile and nothing else. This is why the revision work in decision 1 comes first.
- `src/ui/ui_state.cpp`: the workspace, panel geometry and active tool move into the document's state tree as ordinary nodes, so switching workspaces is a transition like any other and panel views subscribe instead of reading a controller.
- `src/application/app_engine.cpp`: a session holds one state and one store. The UI controller and the history engine stop being peers of the document.
- Mutations route through one apply function. `LayerStack` methods and `Document::resizeImage`, `resizeCanvas` and `crop` keep their signatures as wrappers that build a transition and apply it, so the test suite keeps working while callers migrate.

## Migration order

1. **Revisions and invalidation keys.** Tile revisions in `TiledCanvas`, a revision on `Layer`, one place that bumps them. No behaviour change, and the existing tests must pass untouched.
2. **Colour boundary.** Import converts once, export converts once, `DocumentSpec` splits working and output profile, and the colour maths becomes unreachable from the render path except through those boundaries.
3. **Pass graph with cached layer passes.** Compositor split into content and merge passes, pass outputs in `TileCache`, filters available as passes.
4. **State model and history.** UI state folded into the document state, history rewritten as transitions on that state.

Each step ships on its own. Step 1 is a prerequisite for steps 3 and 4. Step 2 touches only the edges of the pipeline and can go in parallel with step 1.

## Out of scope for now

- Scheduling the pass graph across threads, and moving passes onto the GPU. The boundaries are drawn so that this is possible; doing it is a later project.
- Soft proofing, device links and ICC file parsing. One working space plus the transforms between the spaces already named is enough at this stage.
- CMYK and Lab as document working spaces. They stay conversion helpers.
- Plugin access to the graph or the state tree. Plugins keep the `Document&` callback until the state model has settled.
- Text rasterisation and a glyph renderer. Typography keeps returning shaped runs; turning them into pixels is separate work.
- Shared pass caches across open documents.

## First slice

Cache the layer passes behind the compositor, and nothing else.

- `TiledCanvas`: a revision per tile, bumped in `setPixel`, plus an accessor. About 80 lines.
- `Layer`: a revision field and a bump helper, called from the places that change a layer. About 40 lines.
- A `LayerPassCache` over `TileCache`, keyed by pass id, tile and input revisions, with an explicit invalidation path per layer. About 200 lines.
- `compositor.cpp`: `compositeDocument` renders each visible layer into a cached surface, then merges the cached surfaces in order. Adjustment and clipping behaviour unchanged. About 120 lines changed.
- Tests: a second composite with no edits does no layer work; a pixel edit on one layer recomputes that layer's tiles and the merge only; an opacity change recomputes the merge only. About 120 lines.

Rough size: half a day to a day for the slice with its tests, landing behind the existing `compositeDocument` signature so no other module has to change.
