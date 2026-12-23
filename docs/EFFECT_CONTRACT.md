# The effect contract, and where its shape came from

`qd::fx::Effect` (engine/include/qd/fx/Effect.h) is the engine's effect interface. Its shape is taken from the model
Adobe documents for After Effects effect plug-ins, because that is the host our effects are measured against and
because a project has to be able to move between the two. Nothing below is copied from that documentation or from
its sample code: this page records our decisions, with their model named as the source.

## 1. The two passes

**Theirs.** A pre-render pass where the host says which rectangle it needs and at what bit depth, and the effect asks
for the input it needs and answers with the output extent it will produce - which may be smaller than the request.
Then a render pass that gets only what was checked out and fills only that extent.

**Ours.** The same two passes: `preRender` answers `input`, `output`, a content dependency and a note; `render` reads
the declared source rect and fills the declared target rect. The content dependency is a property of the effect and
may not vary with the request, because the host caches against it. A host may pre-render without rendering.

**Left out.** Field and channel-mask handling, pre-render data passed between the passes, and multiple layer inputs.
We have no interlaced frames, no per-channel requests and no effect that takes more than one input. What we added
instead is one temporal input (an offset, so an effect can ask for the previous frame), because motion detection
needs it and nothing in their model maps onto a host that is not a layer stack.

## 2. Parameter types

**Theirs.** Angle, arbitrary data, button, checkbox, colour, fixed/float slider, layer, null, percent, point, popup,
slider, group/topic - each with its own creation call, and a UI event model for custom interfaces.

**Ours.** Four kinds: slider, checkbox, popup (with named choices), and colour (four components). A parameter declares
how many values it consumes, so a host can pass a flat array without knowing the kinds.

**Left out.** Angle, point, layer, button, arbitrary data, groups, and the UI event model. No effect we have needs
them, and the UI event model in particular would be an interface designed around a custom effect panel that does not
exist yet. They go in when an effect that needs one of them is written.

## 3. The install folder and its manifest

**Theirs.** A module in the host's plug-in folder, with its resources and its identity declared to the host before any
of its code runs.

**Ours.** A folder: `<id>/effect.json` plus the module the manifest names beside it. The manifest is read and
validated - id, name, version, category, library file name, parameters - before anything in the folder is executed,
and a manifest that is wrong refuses the effect instead of half-loading it. Copying the folder in is the install;
deleting it is the uninstall. No server, no account, nothing downloaded.

**Left out.** A signature or trust prompt, per-effect resource files, and loading the module itself - stage 1 reads
and validates the manifest, and loading arrives with the first effect that ships as a module rather than as built-in
code.

## What proves the shape

`fx.linear.overlay` (engine/src/fx/LinearOverlay.cpp), built against this contract and nothing else: it asks for the
whole frame and the previous frame, declares `WholeFrame` as its content dependency, and fills only the extent it was
asked for. tests/test_fx_linear.cpp is the still-frame proof; the motion proof on real decoded frames is in the pull
request that added the temporal input.
