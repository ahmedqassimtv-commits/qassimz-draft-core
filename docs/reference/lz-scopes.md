# LZ Scopes: what it is, what we may take, and the gap it shows

He sent `lz-scopes-1.20.0.zip`: LZ Scopes, by Lars Zumpe (Lars Zumpe Medienproduktion). A software waveform
monitor, vectorscope, histogram and CIE diagram with network and SDI inputs - an Electron and TypeScript application
rendering through WebGL2, shipped as a desktop app for macOS, Windows and Linux plus a web edition. Version 1.20.0 is
the copy he sent; the project's own pages are at <https://github.com/larszu/lz-scopes> and
<https://larszu.github.io/lz-scopes/>.

## Licence: proprietary, and the verdict is no

Its README says it plainly, in the same words as the LICENSE file:

> Proprietary, © 2026 Lars Zumpe, all rights reserved. Using the published builds is free; redistribution and
> derivative works are not (LICENSE). Not open source: the code is public to read.

The German and English text of the LICENSE says the source is published but ownership is not transferred, and that end
users may install the official builds for free. "Public to read" is not a licence to use.

So, and this is the whole verdict: **no code from it, no porting, no copying of algorithms or source structure, and no
dependency on it.** Nothing from that zip goes into this tree. Reading it to learn what professional scopes do is what
the licence allows, and that is all we do with it.

## What we take

1. **A behaviour checklist.** That project keeps two research documents of its own, both in German and both citing
   primary sources: `docs/research/scope-wuensche.md` (9 October 2026 - what broadcast, live and event people ask a
   scope for, from r/VIDEOENGINEERING threads, manufacturer pages and app notes) and `docs/research/scopes-over-time.md`
   (1 October 2026 - Nobe OmniScope's scope list and the time-trace idea, against published documentation). Between
   them they point at Tektronix application notes, Leader manuals, Telestream PRISM pages and Nobe OmniScope's
   documentation. The list is useful; the code behind it is not ours to use.
2. **Look and layout**, as a reference for what a scope panel should feel like - the same standing as the six Premiere
   screenshots we already hold. Layout is not a licence question; copying their implementation would be.

The rule that follows, and it applies to every row in the table below: **when we implement one of these, the source we
read is the primary source the checklist cites** - the Tektronix app note, the Leader manual, the published standard -
never their TypeScript. If the primary source cannot be found or does not settle the behaviour, the item waits.

## What our scopes do today

From our own code, not from memory:

- `engine/include/qd/scopes/Scopes.h`: waveform (luma, RGB overlay, parade) on an IRE axis from -10 to 110 so overs and
  unders stay visible; vectorscope on Cb/Cr with the 75 % bar targets and the skin-tone line; histogram, 256 bins per
  channel and luma; `Stats` (min/max/mean IRE, clipped fractions); engine-drawn versions with graticule and labels.
- The panel (`apps/filmdraft-2027/ui/ColorAudio.cpp`, `paintScopes`) shows vectorscope, histogram, parade and waveform
  (luma or RGB) side by side, with the scale in 8-bit or float. Its own comment already names what the engine does not
  draw yet: "Vectorscope HLS, YC waveform, tonal ranges, HDR, clamping".
- Audio: `engine/include/qd/audio/Loudness.h` - momentary (400 ms), short-term (3 s) and gated integrated LUFS.

## The gap, row by row

Everything in this table is something LZ Scopes has and we do not, in the order that matters least to most work. The
source column is the primary source to read before implementing, taken from the checklist above.

| # | What a professional scope does that ours does not | Primary source to read | Ours today |
|---|---|---|---|
| 1 | Waveform filters: Flat, Flat reconstructed (sin(x)/x), Low Pass - as on a Tektronix | Tektronix waveform monitor app notes | plain binning, no filter |
| 2 | YCbCr parade beside the RGB one | Tektronix / Leader manuals | RGB parade only |
| 3 | Vectorscope in HLS, and split by tonal range, with a fixed centre box | Nobe OmniScope documentation; Leader manuals | YUV only, one box |
| 4 | Diamond and double diamond, magnifier | Nobe OmniScope (TwinPeaks), Leader | none |
| 5 | CIE diagram / gamut scope | Nobe OmniScope Gamut Scope; EBU R 103 | none |
| 6 | 3D colour cube and hectorscope (level as relief) | Nobe OmniScope documentation | none |
| 7 | Saturation vs luma, channel plot (two channels as X/Y), min/max per line | Nobe OmniScope documentation | none |
| 8 | Picture history and time trace: the picture's colour over time as a strip, vectorscope over time | ProVideo Coalition on movie barcodes; Nobe's Error Logger for the timecode habit | none |
| 9 | Scales beyond 8-bit and float: percentage, nits for PQ/HLG in cd/m², stops, EBU R 103 | EBU R 103; SMPTE ST 2084 (PQ) and BT.2100 (HLG) | 8-bit and float only |
| 10 | Unclipped Y′CbCr as a first-class reading: sub-black and super-white separated from clipping | EBU R 103; Tektronix app notes | overs visible on the axis, not separated |
| 11 | HDR and log measurement: PQ/HLG in cd/m², manufacturer log curves, CST/LUT per measurement point | BT.2100, ST 2084, camera vendors' log white papers | none |
| 12 | False colour, zebra, focus peaking | Leader manuals; Tektronix app notes | none |
| 13 | A QC error log with timecode: gamut violations, luminance limits, blanking, black frames, dead pixels, audio silence | Nobe OmniScope Error Logger; EBU R 103 | none |
| 14 | Audio beyond loudness: surround star, stereo field per band, dBA/dBC Leq, RTA, Dolby E / AC-3 / E-AC-3+JOC (ST 337), room meters | EBU R 128; SMPTE ST 337; ITU-R BS.1770 | LUFS momentary, short-term, integrated |

Two rows are worth separating from the rest because they are the ones a colourist would notice first: **HDR measurement
(11)** and **the QC log (13)**. Both need a real decision about what the picture pipeline hands a scope - the scopes
measure display-encoded sRGB today (`Scopes.h` says so in its header), and an HDR scope needs the scene-linear
value and the display mapping, not a re-encoded 8-bit frame. That is an engine question before it is a scope question.

## What this page is not

It is not a plan and not a queue. It is the record of what the file is, what its licence allows, and where our scopes
stand against what the industry measures - so that the next conversation about scopes starts from the table instead of
from a re-reading of somebody else's application.
