# Linear overlay: what to filter, and why (design note, no code)

The effect draws on everything motion proposes. On real footage that is too much. This note records the options and
the evidence behind each one, so the work can resume without re-deriving it. Nothing here is implemented, and no
threshold was changed to produce the pictures it refers to.

## What the pictures show

- **testsrc2, two consecutive frames** (`clip-b-motion.png`): 8 regions, mean motion confidence 0.0372, 33,911 pixels
  above 0.5. The boxes land on the scrolling pattern, which is what changed - correct, and useless as an overlay,
  because the whole picture moves.
- **Real football, two frames 0.1 s apart** (`match-motion.png`): 56 regions, mean confidence 0.0804, 162,975 pixels
  above 0.5. The goalkeeper and several outfield players are boxed cleanly. The floodlights across the top, the
  advertising boards, patches of crowd and segments of the pitch lines are boxed too.

The second picture is the one that matters: motion finds the players, and it finds the scenery with them. Note when
comparing the two: the football pair is 0.1 s apart (two and a half frames at 25 fps) while the contract asks for the
previous frame, so the football numbers are harsher than the effect's real input.

## The options

| Option | What it does | Evidence it exists for | What it costs |
|---|---|---|---|
| Area and aspect bounds | Reject regions smaller than a player at the far side and wider-than-tall bands. | The board and floodlight boxes are wide and flat; the player boxes are tall. | A player half out of frame or heavily motion-blurred is a wide box, and gets dropped. |
| Confidence floor | Reject regions whose mean motion confidence is low. | Boards and crowd flicker weakly; players move their whole silhouette. Needs measuring per region - not measured yet. | A still-standing player is rejected, which for a tracking overlay is the wrong failure. |
| Operator-marked pitch region | The operator marks the pitch once; regions whose centroid is outside it are dropped. | Every false region in the football picture is above the boards line. One region removes all of them. | A locked-off camera only. A pan or zoom moves the pitch under the region. |
| Motion only vs colour + motion | Combine the two masks (the vendored core has `combineMasks`: colour-and, colour-or, each minus the other). | Colour alone boxed whole bands on saturated content; motion alone boxes boards. Colour-and-motion asks for a region that is both the shirt colour and moving. | Shirt colour is not constant across two teams and two kits; needs two colours or a tolerance wide enough to matter. |
| Temporal persistence | Require a region to survive N frames before drawing it (the core has `temporalConfidenceWindow`). | The boards and lights flicker for one frame; a player persists. | Needs more than one previous frame, which the contract does not carry - it would become "the last N frames" or an effect-side history, and that is a contract decision. |

## What I would choose first

Operator-marked region plus area and aspect bounds. Both are deterministic, explainable to the operator in one
sentence, and between them they remove every false region in the football picture. Persistence is the next best and
the strongest against crowd and boards, but it needs a contract change to carry more than one frame, so it is a
decision rather than a patch. The confidence floor is the one I would measure before choosing: it can only be set from
per-region numbers we do not have yet.

## What this note does not decide

Whether the effect should draw boxes at all on a pan or zoom (the marked region assumption breaks), how many players
the operator expects to track at once, and whether labels should follow a track id across frames rather than a
per-frame component id. Those are questions for the owner, not for the code.
