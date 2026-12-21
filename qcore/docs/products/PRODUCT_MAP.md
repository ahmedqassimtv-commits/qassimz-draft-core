# The Draft programs: product map

**EffectDraft Suite** is the program that installs, updates and launches the apps. The apps are standalone creative
applications built on the shared **Draft Core** engine (`engine/qcore-*`), modeled on the modular architecture of
Adobe Creative Cloud. The 19 settled names, with
what each program does, are listed in the root [README](../../../README.md) ("أسماء البرامج"); this file maps them
onto the technical ids in `config/apps.manifest.json`.

**Display names change; ids do not.** The App ID column is what an installed copy, the catalog and the update
manifest read. It keeps its spelling even where it contains an older product name (`filmcraft`, `effectdraft`,
`mediadraft`). The Product Name column is what a person sees, and it follows the settled list.

## Core User-Facing Applications

| App ID | Product Name | Adobe Equivalent | Primary Domain | Wave |
|---|---|---|---|---|
| `qassimz-draft` | EffectDraft Suite (the hub; its own name is still open) | Creative Cloud Desktop | Suite launcher, installer, updates, account, licensing, fonts, plugins, assets | Wave 0 |
| `photodraft` | FotoDraft | Adobe Photoshop | Raster imaging, layers, masks, retouching, compositing | Wave 1 |
| `vectordraft` | VectorDraft | Adobe Illustrator | Vector illustration, paths, typography, logos, SVG/PDF | Wave 1 |
| `fontdraft` | FontDraft (not in the settled 19) | Adobe Fonts / Manager | Font indexing, preview, variable axes, activation across suite | Wave 1 |
| `mediadraft` | DraftEncoder | Adobe Media Encoder | Background encoding queue, transcoding presets, watch folders | Wave 2 |
| `assetdraft` | AssetDraft | Adobe Bridge | Universal asset browser, XMP metadata, contact sheets, review | Wave 2 |
| `filmcraft` | FilmDraft Pro | Adobe Premiere Pro | Non-linear video editing (NLE), timeline, tracks, export | Wave 2 |
| `audiodraft` | AudioDraft | Adobe Audition | Waveform & multitrack audio editing, mixing, restoration | Wave 2 |
| `effectdraft` | EffectDraft | Adobe After Effects | Motion graphics, VFX compositing, keyframe animation | Wave 3 |
| `lightdraft` | LightDraft (not in the settled 19) | Adobe Lightroom Classic | Photo catalog, RAW development, non-destructive color grading | Wave 3 |
| `pagedraft` | LayoutDraft | Adobe InDesign | Multi-page layout, publishing, typography, print PDF | Wave 4 |
| `docdraft` | PDFDraft | Adobe Acrobat Pro | PDF creation, editing, forms, redaction, signing, security | Wave 4 |
| `uidraft` | InterfaceDraft | Adobe XD (Figma-class) | UI/UX design, components, auto-layout, interactive prototyping | Wave 4 |

## Settled names that have no technical id yet

These programs are in the settled list and are planned, but no id exists for them in this repository yet. An id is
assigned when a program starts, and it is technical: it does not follow the display name.

| Product Name | Adobe Equivalent | Primary Domain |
|---|---|---|
| DrawDraft | Adobe Fresco | Drawing and painting |
| ColorDraft | Adobe Color | Colour palettes, themes and gradients |
| ModelDraft | Substance 3D Modeler | 3D modelling and sculpting |
| TextureDraft | Substance 3D Painter | Painting textures on 3D models |
| MaterialDraft | Substance 3D Designer | Building materials for 3D |
| SceneDraft | Substance 3D Stager | Staging and rendering 3D scenes |
| CharacterDraft | Character Animator | Animating characters from face and voice |
| DocumentDraft | InCopy | Writing and editorial workflows |
| QuickDraft | Adobe Express | Quick designs, social posts and short videos |

## Architectural Decision: DraftEncoder vs. AssetDraft

Following Adobe's separation of **Media Encoder** and **Bridge**, `mediadraft` is dedicated strictly to background encoding/render queues and watch folders, while `assetdraft` serves as the suite-wide visual asset and metadata browser.

## Internal Platform Components (Not User Products)

- `apps/qassimz-host`: Shared desktop host shell (Win32 + WebView2) transitioning into a shared runtime via `engine/qcore-host`.
- `apps/qassimz-ipc-worker`: Isolated out-of-process worker for heavy/untrusted I/O, decoding, and rendering.
- `apps/qassimz-smoke` and `apps/webview-smoke`: Internal QA and CI smoke harnesses.

## Deferred Wave 5 Expansion Candidates

To be scoped only after Waves 0–4 reach production maturity (L3+):
`animatedraft` (Animate), `characterdraft` (Character Animator), `drawdraft` (Fresco), `copydraft` (InCopy), `webdraft` (Dreamweaver), `expressdraft` (Express), `aidraft` (Firefly), `modeldraft` / `materialdraft` / `paint3ddraft` / `stagedraft` (Substance 3D).
