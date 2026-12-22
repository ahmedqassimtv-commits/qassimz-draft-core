# AETK

A C++ toolkit that wraps Adobe's effect SDK so a plug-in author writes objects instead of suite calls: a base class a
plug-in derives from, wrappers that release host handles when they go out of scope, one error type, and a plug-in
laid out as a folder with a manifest.

**Licence:** MIT for the toolkit itself. It also carries Adobe SDK sample code, which is **not** MIT and must never be
copied into this repository - and neither may anything from the toolkit itself, because the parts worth having are
wrappers around Adobe's headers.

**What we took.** The shape only, and only where our own effect contract needed it: a base class (`qd::fx::Effect`),
handles that release themselves (`qd::fx::FrameLease` and the source/target frames built on it), one error type
(`qd::Result`), and an effect installed as a folder with a manifest (`effect.json` beside the module).

**What we did not take.** Every line of its code. Its wrappers exist to hold Adobe's suites and handles, and we have
neither; its structure was useful as a question ("what would this look like if the host were ours?"), not as a
template.

**Status:** read for shape. Nothing in the engine cites it or depends on it.
