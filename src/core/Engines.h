#pragma once
// Engines on this machine: versions the hub installed from releases (<engines dir>/<version>/, marked with
// hub-engine.json) and engine folders added by hand (an unpacked archive or a source checkout with a build).
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/Job.h"
#include "core/Releases.h"

namespace hub {

inline constexpr const char* kInstallMarker = "hub-engine.json";

struct EngineInstall {
    enum class Source { Release, Local };
    std::string version;            // "0.5.0"; empty when it cannot be told
    std::filesystem::path root;     // the engine folder
    std::filesystem::path editor;   // the editor executable; empty when not built yet
    Source source = Source::Local;
    std::string commit;             // releases: the commit it was built from
    std::string date;               // releases: the publication date
    bool hasEditor() const { return !editor.empty(); }
};

// What an engine folder is: its version (core/include/me/core/EngineVersion.h, else CMakeLists.txt) and its editor
// (bin/ of an installed engine, build/<config>/bin of a source checkout). nullopt when it is no engine folder.
std::optional<EngineInstall> detectEngine(const std::filesystem::path& folder);

// The installed releases under enginesDir.
std::vector<EngineInstall> scanInstalled(const std::filesystem::path& enginesDir);

// Installed releases + local folders, sorted by version (newest first; a release before a local folder of the same version).
std::vector<EngineInstall> allEngines(const std::filesystem::path& enginesDir, const std::vector<std::string>& localFolders);

// The engine for a version: a release first, then a local folder. nullptr when none.
const EngineInstall* findEngine(const std::vector<EngineInstall>& engines, const std::string& version);
const EngineInstall* newestEngine(const std::vector<EngineInstall>& engines);

// Downloads the release's archive for this platform, checks it against the manifest, unpacks it into
// <enginesDir>/<version>/ and marks it. Blocking; status shows the stage and progress and can cancel.
bool installRelease(const EngineRelease& release, const ReleaseManifest& manifest, const std::filesystem::path& enginesDir,
                    const std::filesystem::path& downloadDir, JobStatus& status, std::string* error);

// Removes an installed release (never a local folder).
bool uninstallEngine(const EngineInstall& engine, const std::filesystem::path& enginesDir, std::string* error);

// An engine's source, to change the engine itself: a git clone of the engine repository at the release's tag.
// The clone is then added as a local engine (it has no editor until it is built).
std::string engineSourceUrl(const std::string& repo);                // "owner/name" -> https://github.com/owner/name.git
std::string engineSourceFolderName(const std::string& version);      // "multi-engine-0.5.0"
std::vector<std::string> engineSourceCloneArgs(const std::string& url, const std::string& version, const std::string& folder);

// The archive tool: the system's tar (bsdtar on Windows 10+, which also reads .zip).
std::filesystem::path tarProgram();

}  // namespace hub
