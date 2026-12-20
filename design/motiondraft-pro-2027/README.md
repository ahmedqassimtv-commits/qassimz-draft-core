# MotionDraft Pro 2027 — UI handoff package

Read this file first, then `HANDOFF.md`.

## What this is
The complete user interface for MotionDraft Pro 2027 (EffectDraft), designed screen by screen.
Your job is to build it in **Qt/QML** on top of the existing MotionDraft engine.
Every feature shown here is already supported by the engine.

- Layout reference: **Adobe After Effects only**. Panels, menus, timeline columns and behaviour follow After Effects.
- Identity: magenta `#D65BFF` (text on it `#22082B`) and the two slanted cuts from the MotionDraft logo.
- Fonts: **Barlow** for the UI, **Azeret Mono** for numbers and timecode, **Vazirmatn** for Arabic.
- The EffectDraft logo appears only on the splash screen, white, bottom right. It never appears inside the app.

## Folders
| Folder | Contents |
|---|---|
| `HANDOFF.md` | The full spec: tokens, every screen, behaviour, states, themes, right-to-left rules, effects, shortcuts, the engine contract. |
| `boards/` | 341 screens and components as HTML files (`*.dc.html`). Each one is one screen at its exact pixel size. |
| `boards/canvas.json` | The index: every board's title, page (section) and size. Use it as the table of contents. |
| `assets/photos/` | The real photos shown in the Composition panel and thumbnails. Placeholders: in the app, show real layer frames. Licences are in `SOURCES_AND_LICENSES.txt` (Pexels, free for commercial use). |
| `assets/scopes/` | Lumetri Scopes images computed from those photos. In the engine, compute the scopes on the GPU every frame using the formulas in `HANDOFF.md`. |
| `icons/` | The icon pack: 112 UI icons and 130 effect icons, as SVG and PNG at every size. |

## How to read a board
- Open any `boards/*.dc.html` in a text editor. Sizes, colours, spacing and fonts are written out in px and hex. Copy them exactly.
- `{{name}}`, `<sc-for>` and `<sc-if>` are template placeholders, filled by the script at the bottom of each file. That script holds the data: layers, keyframes, effects, states.
- `<dc-import name="Icon" glyph="…">` means "use the icon with this name" from `icons/`.
- `<dc-import name="Photo" scene="…">` means "show a video frame". The matching file is in `assets/photos/`.
- The files won't open as finished pages straight in a browser, because they need the design canvas to run. To see a screen as it looks, use the canvas link: https://claude.ai/artifact/Q2w9DsRwX6kcEmTUSEM3s2

## Suggested build order
1. Tokens and components (the `components` and `icons` pages).
2. The Default workspace (`Main`): panels, docking, Composition, Timeline.
3. The other workspaces, panels, dialogs and Preferences.
4. Menus and states.
5. Effects: inside the app, the catalogue, their file types.
6. The light theme and the Arabic right-to-left layout.

Support: support@effectdraft.com
