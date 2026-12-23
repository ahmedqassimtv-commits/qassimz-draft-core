# Colour conversions: one module in the engine, tested against published numbers

Recorded at the owner's request. Not started, and it sits behind the defect list like every other engine item.

## What it is

The suite needs one colour module, not one per program. The conversions are the same maths everywhere, and two programs disagreeing about what Rec.709 means is the kind of defect that only shows up after export.

What each program actually needs:

- **MovieDraft / FilmDraft**: Rec.709 and Rec.2020, PQ and HLG (Rec.2100), ACES (2065-1, ACEScg, ACEScct), and YCbCr for 601/709/2020 - the last one is on the decode and export path already.
- **FotoDraft**: CMYK, Adobe RGB, ProPhoto, Display P3, CIELAB and CIELCH, plus a delta-E for the comparisons a colour picker needs.
- **The UI**: sRGB, and nothing more.

## How it gets built

1. One module, with the transfer functions and the matrices written from the published specifications - ITU-R BT.709, BT.2020, BT.2100, the ACES documents, and Adobe's own published primaries. No code from any library, whatever its licence: this is arithmetic, and arithmetic has a specification.
2. Every conversion carries a test against a published reference value - a known input and its known output - rather than a test that the code agrees with itself. A round-trip test proves consistency; a reference value proves correctness, and only the second one catches a wrong matrix.
3. It lands in batches, in the order the programs need it, not all at once.

## What was looked at and not taken

`colorcpp` (GPLv3) covers most of this list, including ACES, ICtCp and Resolve `.cube` LUTs. Not usable: GPLv3 in a closed-source program makes the program GPL. The separate-process boundary that works for x264 does not work here - a header-only library becomes part of the binary, and colour conversion runs thousands of times per frame, so a process boundary is the wrong shape. Its content is still useful as a checklist of what the space set should be.
