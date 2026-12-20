#pragma once
// Engine releases: GitHub Releases of the engine repository that carry engine-release.json (the manifest written
// by the engine's release workflow, see docs/design/releases.md in the engine repository).
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace hub {

inline constexpr const char* kDefaultEngineRepo = "kaybenot/multi-engine";
inline constexpr const char* kManifestName = "engine-release.json";
// The newest manifest format this hub understands. A release with a higher one needs a newer hub.
inline constexpr int kManifestSchema = 1;

struct ReleaseAsset {
    std::string name;
    std::string url;  // browser_download_url
    uint64_t size = 0;
};

struct EngineRelease {
    std::string version;  // "0.5.0" (the tag without its "v")
    std::string tag;
    std::string title;
    std::string notes;  // markdown (the CHANGELOG section)
    std::string date;   // published_at, "2027-01-10T12:00:00Z"
    std::string htmlUrl;
    bool prerelease = false;
    ReleaseAsset manifest;
    std::optional<ReleaseAsset> archive;  // MultiEngine-<version>-<platform>.zip/.tar.gz for this machine, if built
};

struct ManifestAsset {
    std::string platform, file, root, sha256, editor;
    uint64_t size = 0;
};

struct ReleaseManifest {
    int schema = 0;
    std::string version, tag, commit, date;
    int packageAbi = 0;
    std::vector<ManifestAsset> assets;
    const ManifestAsset* find(const std::string& platform) const;
};

// GET /repos/{repo}/releases (a JSON array) -> releases with a manifest and a version tag, newest version first.
bool parseReleases(const std::string& json, const std::string& platform, std::vector<EngineRelease>& out, std::string* error);
bool parseManifest(const std::string& json, ReleaseManifest& out, std::string* error);

// The GitHub API request headers (a token raises the rate limit from 60 to 5000 requests an hour).
std::vector<std::pair<std::string, std::string>> githubHeaders(const std::string& token, bool json = true);

// Fetches every release of the repository (blocking).
bool fetchReleases(const std::string& repo, const std::string& token, std::vector<EngineRelease>& out, std::string* error,
                   const std::atomic<bool>* cancel = nullptr, const std::string& apiBase = "https://api.github.com");
// the manifest asset (a public download: no token)
bool fetchManifest(const EngineRelease& release, ReleaseManifest& out, std::string* error);

}  // namespace hub
