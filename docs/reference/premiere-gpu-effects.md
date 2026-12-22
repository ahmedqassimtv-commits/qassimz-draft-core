# GPU effects: the one rule worth taking from Premiere's model

The owner sent the Premiere SDK guide's section on GPU effects. We are not building GPU effects yet - everything is CPU - but one rule in it changes how our effect contract has to be shaped when we do, so it is recorded here.

## What their model says

- A GPU effect is a separate entry point from the ordinary one, and the host only calls it when the project is set to GPU rendering.
- The decision to render on the GPU is taken **when the effect instance is created** - when the effect is applied or a parameter changes - not per frame.
- There is **no API to fall back to software rendering in the middle of a render**. The effect has to be reasonably sure it has the resources before it opts in.
- Before opting in, the effect asks the device for its capabilities and checks whether it meets the minimum for acceleration. It also has a way to ask the device to free memory it is not using, with the guide saying explicitly that this costs performance and is for emergencies.
- Sharing data between instances of the same effect on a track item goes through a dedicated suite rather than a global.

## What that means for us

Our effect contract currently declares pre-render and render, with the content dependency and the output extent. It has no GPU declaration, and that was deliberate - one effect is not enough to shape it.

The rule to carry over is the ordering: **a renderer choice is made before work starts, never during it.** If an effect can decide mid-render to stop using the GPU, then every render path has to handle a half-finished GPU frame, and the failure shows up as a corrupted frame rather than an error. So when we add a GPU declaration, it belongs in the pre-render answer - "I will render this extent on this device, or I will not take the work" - and the host's job is to refuse the work rather than to pick up the pieces.

The second thing worth taking: capability checking happens before the work is accepted, and a refusal is a normal outcome, not an error. That is the same shape as our sandbox first-frame check, where UNAVAILABLE continues as today with a log line.

## Status

Recorded, not planned. GPU effects are not in v1, and the effect contract stays CPU-only until a second effect needs otherwise.
