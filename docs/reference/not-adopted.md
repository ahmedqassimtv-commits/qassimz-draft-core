# Not adopted, and why

Everything the owner has sent that we looked at and did not take, recorded so it is not re-examined from scratch. Each entry says what it is, its licence, the verdict, and the condition that would reopen it.

| Item | Licence | Verdict | Reopen when |
| --- | --- | --- | --- |
| Adobe Source Libraries 2.0.6 | Boost 1.0 | Not adopted now; one part deferred | Property expressions enter the plan |
| AETK | MIT, but carries Adobe SDK sample code that is not MIT | Shape only, never code | Not planned |
| effects.hpp | MIT | Not adopted | Never, unless purity tracking becomes a goal |
| cppeff (Ghica et al., OOPSLA 2022) | Paper, CC BY 4.0 | Not adopted | Not planned |

## Adobe Source Libraries 2.0.6

Adobe's internal utility library: an XML parser, interned names, a variant type, number and date formatting, unicode, and `adam` - an expression language of about 2,800 lines with its own parser, evaluator, virtual machine, dictionaries, arrays and tests.

The engine already has an XML parser (FCPXML export runs on it), interned strings, a variant type and unicode handling. A second set of primitives for each of those is how a codebase ends up with two of everything, so none of it comes in.

The one genuinely missing piece is `adam`: it is what would let a property be driven by an equation instead of a number. It is **not standalone**. `adobe/config.hpp` includes `<boost/config.hpp>`, and a compile attempt stopped exactly there; taking `adam` would also pull a slice of ASL headers (eve, dictionary, any_regular, name, string, forest, static_table, extents, layout_attributes, poly_placeable). So the real decision is not "adam or not", it is "Boost inside the engine or not", and that decision has not been taken.

Expressions are not in the v1 plan. When they are, this is the first place to look, and the Boost question comes with it.

## AETK

A framework for writing After Effects plug-ins. Every path through it calls Adobe's suites, so nothing in it can run in a program that is not After Effects. What it is worth is its shape: a base class an effect derives from, handle wrappers that close themselves, one error type, and an effect installed as a folder. That shape is what our own effect contract was modelled on, and none of its code came across. It also carries Adobe SDK sample code that is not MIT and must never be copied.

## effects.hpp

A header-only C++ library for tracking how impure a function is - whether it may not terminate, may throw, or refers to global data. It is a code-quality tool, not a renderer; the name collides with visual effects and nothing in it draws anything. Not adopted: the benefit is protection against a class of defect we do not have, and the cost is annotating thousands of existing functions.

## cppeff

A research paper on effect handlers in C++ - algebraic effects, lightweight concurrency, generators, coroutines - built on boost.context. Another name collision with visual effects. Not adopted: the engine's concurrency and coroutine model is already settled, and this would replace it rather than extend it.

## Addendum

These arrived after the page above was written. Same rule: what it is, its licence, the verdict, and what would reopen it.

### Adobe Source Libraries - `adam`, the expression language

Recorded under the entry above as deferred, with one correction: `adam` is about 2,800 lines and is a full language - parser, evaluator, virtual machine, dictionaries, arrays, and tests in the repository. It is the piece that would let a property be driven by an equation instead of a number. It is not standalone: `adobe/config.hpp` includes `<boost/config.hpp>`, and a compile attempt stopped exactly there. Taking it also drags in a slice of ASL headers (eve, dictionary, any_regular, name, string, forest, static_table, extents, layout_attributes, poly_placeable). So the real decision is not "adam or not" - it is "Boost inside the engine or not", and that decision has not been taken. Reopen when expressions enter the plan.

### qtlottie

MIT wrapper by wangwenx190 that loads Skottie or rlottie at run time and gives Qt Widgets and Qt Quick a Lottie player. Not adopted, because the wrapper is not the interesting part: Skottie is already inside Skia and the engine renders on Skia. The interesting part is Lottie playback itself - a Bodymovin JSON animation running as UI animation or as a clip on the timeline - and that is a deferred feature, not in v1. Reopen when the timeline takes animated assets.

### imagelize

MIT, header-only, measures contrast and brightness of an image. Not adopted: the engine already analyses images for scopes and colour, and two metrics do not justify a second path.

### libboard

LGPLv3 (and CeCILL-C), a C++ library that draws and exports vector graphics as PostScript, SVG and FIG. Not adopted: LGPLv3 in a closed-source program means dynamic linking, relink rights and notices - a real constraint - and vector export is not a v1 need.

### Premiere GPU effects model

Not a library - a section of Adobe's Premiere SDK guide about GPU effects. The rule worth keeping is recorded separately in [premiere-gpu-effects.md](premiere-gpu-effects.md): the renderer choice is made before work starts, never during a render.
