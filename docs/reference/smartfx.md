# SmartFX, the two-pass render model

Adobe's model for effects that do not need the whole layer. Instead of being handed a full input buffer and asked for
a full output buffer, an effect is told how much of the output is needed, and it says what input it needs to produce
it. The render is therefore two calls: one that declares, one that fills.

**Licence:** Adobe copyright; the model is documented for plug-in authors, and the documentation and its sample code
are not ours to copy.

**What it changed in our effect contract** (`engine/include/qd/fx/Effect.h`):

- `preRender` answers four things: the source rect the effect will read, the output rect it will fill (which may be
  smaller than the rect it was asked for), a content dependency, and a note explaining an input bigger than the
  output.
- The content dependency may not vary with the request. Their documentation is explicit that a node's content bounds
  cannot depend on the current render request, and a host caches against them; ours states the same rule and the test
  asserts it, by asking for a full frame and for a corner and checking the answer does not move.
- A host may pre-render without ever rendering - it may only want the bounds - so an effect may not assume the second
  pass follows.
- `render` reads only what was declared and fills only the extent it declared.

**What we did not take.** Their structures, field names, channel masks, field handling, pre-render data passed between
the two calls, and multiple layer inputs. We added one thing they have no equivalent for: a temporal input, one time
offset, so an effect can ask for the previous frame - because motion detection needs it and our host is not a layer
stack.
