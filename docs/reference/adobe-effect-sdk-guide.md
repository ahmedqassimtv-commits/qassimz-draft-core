# Adobe After Effects C++ plug-in guide

A community mirror of Adobe's guide for writing After Effects effects and plug-ins: the command model, parameters,
the two-pass render, UI events, and the suites an effect can call.

**Licence:** Adobe copyright, mirrored for educational use. **No text, no example and no code from it goes into this
repository** - not into a comment, not into a doc, not into a test.

**What we used it for.** One thing: the parameter model. It is the full list of parameter kinds a host in this space
offers - angle, arbitrary data, button, checkbox, colour, slider, layer, null, percent, point, popup, group - and it
is what told us our four kinds (slider, checkbox, popup, colour) are a deliberate subset rather than an oversight.
The reasoning is written down in [../EFFECT_CONTRACT.md](../EFFECT_CONTRACT.md).

**What we did not take.** The UI event model, the parameter creation calls, the suites, and everything else. We have no
custom effect UI, so an event model designed from a document would be an interface built for nobody.

**Status:** reference only. It informed the parameter kinds and the content-bounds rule, nothing more.
