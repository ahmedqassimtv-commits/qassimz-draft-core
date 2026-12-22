# Reference material we were sent

This folder is the record of everything the owner sent us to work from, and of what we decided about each item. It
exists so that nothing that matters lives only in a chat: a page per item, in our own words, with the source named on
the page and the licence stated. Nothing here is copied from the source - no text, no code, no examples.

| Item | What it is | Licence | What we took | What we did not | Status |
|---|---|---|---|---|---|
| [Linear](linear.md) | A technical-overlay effect for After Effects and Premiere | MIT | Its dependency-free core, vendored unmodified, and its text seam | Its Adobe glue, its GDI text rasteriser, its own build and tests | Ported; effect built and proven on a still and on real footage; filter design written, not implemented |
| [AETK](aetk.md) | A C++ toolkit wrapping Adobe's effect SDK | MIT, but carrying Adobe SDK sample code that is not | Its shape: a base class, wrappers that release handles themselves, one error type, a folder and a manifest | All of its code | Read for shape only |
| [SmartFX](smartfx.md) | Adobe's two-pass render model for effects | Adobe copyright, documentation | The contract: pre-render declares input and output, render fills only that | Their structures, names and sample code | In the engine: `qd::fx::Effect::preRender` / `render` |
| [Adobe effect SDK guide](adobe-effect-sdk-guide.md) | The community mirror of Adobe's effect plug-in guide | Adobe copyright, educational use | The parameter model, and the rule that content bounds may not vary with the request | Its text, examples and code | Reference only |
| [Hybrid plugins](hybrid-plugins.md) | The pattern of a scripted front-end with a native back-end | n/a (pattern) | The pattern, as the direction for third-party effect UI | A JavaScript runtime in the program, for now | Decision recorded, not built |
| [LZ Scopes and the scope references](lz-scopes.md) | A proprietary scope application, plus libplacebo, Open RV and an unnamed demo | Proprietary (LZ Scopes), LGPL-2.1 (libplacebo), Apache 2.0 (Open RV), unverifiable (the demo) | A behaviour checklist and a look reference; libplacebo as a deferred option; Open RV as a method reference | Its code, shaders and algorithms; libplacebo for now; Open RV as a dependency | Recorded, with the gap table for our scopes |
| [The render path](gpu-render-path.md) | Our own record: what paints the interface, what renders a frame, and what CI actually proves | n/a - ours, not sent to us | The three layers with the file each fact comes from, and how Premiere and Resolve choose a compute API | - | Current |
| [Not adopted](not-adopted.md) | Four libraries and papers we looked at and did not take, each with the condition that would reopen it | Boost 1.0, MIT (AETK, carrying Adobe sample code that is not), MIT (effects.hpp), paper CC BY 4.0 (cppeff) | The verdicts, recorded so they are not re-examined | Everything in them | Recorded |
