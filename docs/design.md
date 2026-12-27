# Multi Engine Hub: design

## Why a separate program

The editor used to start with its own project hub. A hub inside the editor can only ever run one engine version:
the one it belongs to. A separate hub installs several engine versions side by side and opens each project with its
own, like Unity Hub or the Epic launcher.

## Where engines come from

The engine repository publishes a GitHub Release for every version (its release workflow, see
`docs/design/releases.md` in the engine repository). Each release has an archive per platform
(`MultiEngine-<version>-windows-x64.zip`, `MultiEngine-<version>-linux-x64.tar.gz`) and `engine-release.json`:

| Field | Use in the hub |
|---|---|
| `schema` | must be 1 (a higher one: "needs a newer hub") |
| `version`, `tag`, `commit`, `date`, `packageAbi` | shown, written to the install marker |
| `assets[].platform` | the archive for this machine (`windows-x64`, `linux-x64`) |
| `assets[].file`, `size`, `sha256` | the download is checked before unpacking |
| `assets[].root` | the single top folder of the archive, moved to `<engines dir>/<version>` |
| `assets[].editor` | the editor inside it (`bin/editor.exe`) |

The release list is `GET https://api.github.com/repos/kaybenot/multi-engine/releases` (no token for a public
repository; 60 requests an hour per address, a token in Settings raises that). Only releases with
`engine-release.json` and a version tag are listed; drafts never.

## Installing

1. Download the archive into `HubDownloads/` (`*.part` until complete), with progress and cancel.
2. Check its size and SHA-256 against the manifest.
3. Unpack with the system's `tar` (bsdtar on Windows 10+ reads .zip) into `<engines dir>/.staging-<version>/`.
4. Move `<root>` to `<engines dir>/<version>/` (same drive: a rename) and write `hub-engine.json`.

An engine folder without `hub-engine.json` is not the hub's, so a half-finished install never shows up as installed.
Uninstalling renames the folder to `.removing-<version>` first, then deletes it; only folders inside the engines
folder that carry the marker are ever deleted.

Default engines folder: `%LOCALAPPDATA%\MultiEngine\Engines` (Windows), `~/.local/share/MultiEngine/Engines` (Linux),
`~/Library/Application Support/MultiEngine/Engines` (macOS).

## Local engines

A folder added by hand: an unpacked archive or a source checkout. Its version comes from
`core/include/me/core/EngineVersion.h` (installed engines carry the core headers as part of the SDK; older engines
had it in `Version.h`), else `CMakeLists.txt`; its editor from `bin/`, else `build/<config>/bin/`. A release and a
local folder of the same version: the release is used unless the project was opened with the local one ("Open with"),
which the hub remembers per project.

**Get source** (next to an installed release) is the way to change the engine: `git clone --branch v<version>` of the
engine repository (Settings, default `kaybenot/multi-engine`) into `<folder>/multi-engine-<version>`, with the whole
history so that a change can become a pull request, then added as a local engine. Release archives carry no source:
games are written against the public API (C# with XML docs, the SDK headers, documentation, the editor's MCP tools),
which is enough for game code, and a clone gives what a source zip would not (history, branches, pull requests).

## Projects

The hub keeps a list of project folders (on the first start it takes the editor's `recentProjects`). It reads each
`.meproject` (`name`, `engineVersion`) on a worker thread every few seconds. Opening a project:

- its engine (the remembered choice, else a release of `engineVersion`, else a local folder of it) starts as
  `<editor> --project <folder>`, output to the hub's `logs/` folder;
- no such engine: install it (when there is a release with a build for this platform) or open with the newest one;
- another version than the project's: a confirmation first (an upgrade cannot be undone by older engines).

New projects are made by the engine itself: `<editor> --create-project <parent> --name <name> --game-type <type>
[--preset <id>] [--git]` (engine 0.4.0 and newer) copies that version's template and opens it. The hub waits until the
`.meproject` appears, or reports the editor's log when it ends without one.

The presets (the settings a project starts with, by the kind of game) belong to the engine: the hub reads
`templates/project-presets.json` of the chosen engine (`id`, `name`, `what`) and takes the translations of these texts from
that engine's `editor/locales/<language>.json`. An engine without the file gets no `--preset`, and the row is not shown.

## Packages

The Packages page lists the engine's package registry: `index.json` in the GitHub repository
`kaybenot/multi-engine-packages` (Settings > Package registry for another one), the format described in
`docs/design/package-registry.md` of the engine repository. The hub reads `id`, `displayName`, `description`, `author`,
`category`, `license`, `keywords`, `repository`, `documentation`, `publicKey` and each version's `version` and `engine`
(a range such as `^0.5.0`, matched the engine's way against every installed engine), and older indexes that list a
`git` repository. A package whose `publicKey` is in the index's `revokedKeys` (a leaked key) is marked, with the date
and the reason: the editor refuses to install it. The hub only shows the list and opens a package's manual or repository (https links only); installing,
the download's SHA-256 and the publisher's signature are the editor's job, because a package goes into one project.
`ME_HUB_REGISTRY_FILE` reads a saved index instead (screenshots, tests).

## Releases

The same flow as the engine's (its `docs/design/releases.md`): `.github/workflows/release.yml` runs on every push to
`main`. When the version in `CMakeLists.txt` has no tag yet, the push is the merge of a release pull request: the
workflow builds the hub for Windows, Linux and macOS and publishes `v<version>` with the version's `CHANGELOG.md`
section as notes; the tag is made only after every platform built. Otherwise `scripts/release/release.py prepare-pr`
rewrites the branch `release/next` (the next version: minor by default, `release:patch` / `release:major` labels on
the release pull request; the changelog from the merged pull requests, without `skip-changelog` ones) and opens or
updates the "Release v<version>" pull request. GitHub Actions must be allowed to create pull requests (Settings >
Actions > General).

`.github/workflows/discord.yml` posts published releases and failed runs on `main` to the project's Discord server with
the engine's action (`docs/design/discord.md` in the engine repository, also the setup).

## Stack

C++20, SDL3 and Dear ImGui with SDL's 2D renderer: the editor's stack and look (its "Multi" theme), and one
executable that needs nothing installed. HTTPS through WinHTTP on Windows and libcurl on Linux and macOS; SHA-256 of its own.
UI translations are compiled in.

## Later

- The hub updating itself (its own releases carry a version).
- Engine modules (Linux / Windows build support, documentation) as separate downloads.
