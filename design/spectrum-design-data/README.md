# Spectrum design data

Source files, unchanged, from Adobe's open-source Spectrum Design Data, under the Apache License 2.0 (`LICENSE`, `COPYRIGHT`):

- `tokens/`: `@adobe/spectrum-tokens` 15.9.1, https://github.com/adobe/spectrum-design-data
- `global-vars.css`: `@spectrum-css/tokens` 16.0.2 (only its animation durations and curves are read), https://github.com/adobe/spectrum-css

`tools/draftui/gen_design_tokens.py` reads them and writes `draftui/include/draftui/DesignTokens.h`: the sizes, spaces,
corners, type sizes, shadows and motion DraftUI draws with, by name. That header is a modified work of these files.

How long each kind of change takes, what moves in it and how far a pressed control goes back (`draftui/Motion.h`,
`draftui/Flow.h`) follow the components of `@react-spectrum/s2` 1.9.0, https://github.com/adobe/react-spectrum, under the
same licence; none of its code is copied. The Spectrum site names the kinds of motion and leaves their times to these.

The measures and the greys of each control by its size (`draftui/Component.h`: button, picker, text field, checkbox, radio,
switch, menu, popover, tooltip, dialog, progress bar) are what this data's `relationships` say for a desktop in the dark theme.
What was measured in the owner's recording of an editor (the timeline, the mixer, the strips under the monitors) keeps those
measures.

Not taken: Adobe's typefaces (they are not in these files and are not open source), names, logos and product icons.
FilmDraft Pro keeps its own typeface and its amber accent.
