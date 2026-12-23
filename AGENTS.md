# Working on Multi Engine Hub

Notes for anyone changing the hub, people and AI agents alike. What the hub does and why: [design](docs/design.md).

## Layout

```
src/core/     the logic, no UI (library hub_core; the tests link only this). Included as "core/X.h": a bare
              "Process.h" would be found for the CRT's <process.h> on Windows (case-insensitive)
  Releases      GitHub Releases + engine-release.json (the manifest the engine's release workflow writes)
  Engines       installed releases (<engines dir>/<version>/hub-engine.json), local engine folders, install / uninstall
  Projects      reading .meproject files, the editor's command line (--project, --create-project)
  Settings      settings.json in the user's config folder
  Http          HTTPS GET: WinHTTP (Windows), libcurl (Linux, macOS); file:// for tests
  Process       child processes (editor, tar, git) with their output in a log file
  Sha256, Version, Paths, Shell (file manager, recycle bin)
src/app/      the window: SDL3 + Dear ImGui (SDL_Renderer), HubApp (pages and dialogs), Theme (the editor's look), I18n
assets/       the icon (.ico, .icns, .png), copied from branding/generated in the engine repository
              fonts/: DejaVu Sans, compiled in for systems without Segoe UI or San Francisco (Linux)
locales/      UI translations (<code>.json, compiled into the executable)
tests/        hub_tests (logic, incl. a full install from a file:// release), data/ (a saved GitHub answer)
scripts/      check_locales.py (every UI text translated), release/ (the release pull request, release notes; with tests)
```

## Building and testing

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build
python3 scripts/check_locales.py
```

`MultiEngineHub --page engines --screenshot out.bmp` draws a page and saves it (documentation images; set
`ME_HUB_RELEASES_FILE` to a saved `GET /releases` answer to show releases without GitHub).

CI (`.github/workflows/ci.yml`) builds and tests on Windows, Linux and macOS on pushes to `main` and on pull requests.
**Releases** work like the engine's: never change the version by hand. Every push to `main` refreshes the
"Release v<version>" pull request (branch `release/next`: the version in `CMakeLists.txt` and a `CHANGELOG.md` section
from the titles of the merged pull requests, so write titles that read well in a changelog). Merging it builds Windows,
Linux and macOS, tags `v<version>` and publishes the GitHub Release. Label a pull request `skip-changelog` to leave it
out; label the release pull request `release:patch` or `release:major` to change the default minor bump.

## Conventions

- Everything in the repository and on GitHub is in English; the only other languages are the UI translations.
  UI texts are English in the code (`tr("Install")`, `trf("Installing {}", v)`) and translated in
  `locales/<code>.json`; keep `{}` placeholders. `scripts/check_locales.py` fails on a missing or unused text.
- C++20, the style of the engine (4 spaces, 160 columns). The hub stays one executable with no data files.
- The contract with the engine is `engine-release.json` (schema 1, see the engine's `docs/design/releases.md`) and
  the editor's command line. A change to either needs the engine's side first; a hub must keep reading older
  releases.
- Work that blocks (network, unpacking, scanning projects) runs on a worker thread; the UI polls its state.
- The hub is MIT ([LICENSE](LICENSE)). A new third-party library must have a permissive license and gets a row and its
  license text in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), which the release ships next to the executables.
- Add tests to `tests/hub_tests.cpp` for logic; the UI is checked by running it.
