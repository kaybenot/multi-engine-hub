# Multi Engine Hub

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/logo-on-dark.svg">
  <img src="docs/images/logo-on-light.svg" alt="Multi Engine" height="72">
</picture>

[![Discord](https://img.shields.io/badge/Discord-join-5865F2?logo=discord&logoColor=white)](https://discord.gg/RyXw2FUbUJ)
[![CI](https://github.com/kaybenot/multi-engine-hub/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/kaybenot/multi-engine-hub/actions/workflows/ci.yml?query=branch%3Amain)

The start point of [Multi Engine](https://github.com/kaybenot/multi-engine): installs engine versions side by side
from the engine's GitHub Releases and opens every game project with the engine version it belongs to.

![Projects](docs/images/projects.png)

- **Projects**: your game projects with the engine version each was saved with. Click one to open it in the editor of
  that version. A version that isn't installed can be installed from there, or the project opened with another
  engine (the hub warns before an upgrade). New projects are made by the chosen engine's own editor, so the template
  always matches the engine. Projects can also be added from a folder or cloned from git, and deleted with their files (to the recycle bin, or
  permanently).
- **Engines**: installed versions, the releases on GitHub with their changelogs, install / uninstall, and local engine
  folders (an unpacked engine or a source checkout with a build, for working on the engine itself). **Get source**
  next to an installed version clones the engine repository at that version's tag and adds it as a local engine.
- **Packages**: the engine's free package registry (packages in their own GitHub repositories), with search,
  categories, which version fits your engines, and links to each package's manual and repository. Packages are
  installed into a project in the editor's Package Manager.
- **Settings**: language (English, Polish), interface scale, where engines and new projects go, the engine
  repository, an optional GitHub token and the package registry.

![Engines](docs/images/engines.png)

## Download

Get `MultiEngineHub.exe` (Windows), `MultiEngineHub-linux-x64.tar.gz` (Linux) or `MultiEngineHub-macos-arm64.zip`
(macOS, Apple Silicon) from the [releases](https://github.com/kaybenot/multi-engine-hub/releases) and run it: nothing
else is needed for the hub itself. The engine needs the .NET 8 SDK and a GPU with Vulkan 1.3 (on a Mac Vulkan comes
from MoltenVK, which the engine brings along).

macOS: the hub is not signed with an Apple Developer ID, so the first start is right-click > Open (or System Settings >
Privacy & Security > Open Anyway). Engines the hub installs need nothing like that.

On the first start the hub takes over the list of recent projects from the editor.

## Building

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release
```

Windows: Visual Studio 2022 or newer. Linux: a C++20 compiler, CMake, ninja and
`libcurl4-openssl-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev`.
macOS (Apple Silicon, macOS 14+): the Xcode command line tools and CMake; the build makes `MultiEngineHub.app`.
SDL3, Dear ImGui and nlohmann/json are downloaded by CMake. `-DHUB_BUILD_APP=OFF` builds only the logic and its tests.

How it works: [design](docs/design.md). Working on the hub: [AGENTS.md](AGENTS.md).

## License

[MIT](LICENSE). The libraries built into the hub (SDL, Dear ImGui, nlohmann/json) are listed with their licenses in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
