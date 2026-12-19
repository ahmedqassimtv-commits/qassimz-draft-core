# DraftUI boards

The 296 FilmDraft Pro 2027 design boards as drawing lists, made by `tools/draftui/extract_boards.py` from the
design handoff (`FilmDraftPro-2027-Handoff/boards/*.dc.html`): Chrome lays each board out (in ZT Nature, the
program's font) and every box, text and picture it paints is written to `<Board>.json`; pictures (icons, artwork,
photos) are in `assets/` at 2x. `index.json` lists every board with its size. The program draws them with
`draftui::drawBoard`.

The photos standing in for video frames are from Pexels (free for commercial use): `PHOTOS_SOURCES_AND_LICENSES.txt`.
Regenerate: `python3 -I tools/draftui/extract_boards.py <handoff>/boards draftui/boards` (needs Chrome + Playwright).
