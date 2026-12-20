# FotoDraft engine core — the C++20 graphics editor engine FotoDraft is built on

Clean-room C++20 graphics editor engine and complete Milestone 1–12 documentation suite.

## Project Structure

- `docs/`: Local-only; not part of this repository.
- `screenshots/`: Reference capture directory and checklist.
- `src/`: Modular C++20 engine (`application`, `ui`, `document`, `canvas`, `layers`, `selection`, `brush`, `filters`, `compositing`, `color`, `typography`, `history`, `formats`, `import`, `export`, `plugins`, `gpu`, `cache`, `tests`).

## Build & Run Tests (C++20 + CMake)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure -C Release
```
