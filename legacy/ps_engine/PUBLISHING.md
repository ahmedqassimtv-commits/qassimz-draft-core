# PUBLISHING — what may leave this machine

## Publishable
- `src/` — the engine. Our own implementation.
- `CMakeLists.txt`.
- A README written from scratch, describing this engine on its own terms.

## Local only — never in a public repo, a pull request, an issue, or a chat with a third party
- Everything under `docs/`.

Every file in `docs/` cites evidence extracted from the Photoshop installation on this machine: file
paths, sizes and version strings of their plugins; catalogues of their menus, panels and toolbars;
their design tokens with occurrence counts; their DLL dependency graph; observations of their runtime.
That is their distribution, not our work, and it is the same rule already applied to the After Effects
plugin catalogue: read the interface, write our own implementation, never republish their inventory.

The two that are easy to get wrong:

- `DESIGN_SYSTEM.md` — the Spectrum hex values with occurrence counts are Adobe's design tokens, not
  ours. Shipping their palette in our UI is copying their look, not just describing it.
- `FEATURE_PARITY_AUDIT.md` and `TOOL_SPECIFICATIONS.md` — a feature list is fine to hold privately, but
  these tables are transcribed from their application and name their tools and shortcuts row by row.

If a public repository is wanted, publish `src/`, `CMakeLists.txt` and a fresh README, and keep `docs/`
where it is.
