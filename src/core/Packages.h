#pragma once
// The engine's package registry: index.json in a GitHub repository, listing packages that live in their own
// repositories (see docs/design/package-registry.md in the engine repository). The hub only shows the list; packages
// are installed into a project by the editor's Package Manager.
#include <string>
#include <string_view>
#include <vector>

namespace hub {

inline constexpr const char* kDefaultPackageRegistry = "https://raw.githubusercontent.com/kaybenot/multi-engine-packages/main/index.json";
// The newest index format this hub understands.
inline constexpr int kRegistrySchema = 1;

struct PackageVersion {
    std::string version;
    std::string engine;  // engine versions it works with: "^0.5.0", ">=0.5.0", "0.5.0" (= or newer); empty: any
    std::string url;
};

struct RegistryPackage {
    std::string id, displayName, description, author, category, license, repository, documentation, publicKey;
    std::vector<std::string> keywords;
    std::vector<PackageVersion> versions;  // newest first
    // the registry revoked publicKey (it leaked): the editor installs no version until the author signs with a new key
    bool keyRevoked = false;
    std::string revokedDate, revokedReason;

    // the newest version that works with one of these engine versions (nullptr: none)
    const PackageVersion* newestFor(const std::vector<std::string>& engineVersions) const;
};

// index.json -> packages sorted by name; false (and `error`) when it is not a package index
bool parsePackageIndex(const std::string& json, std::vector<RegistryPackage>& out, std::string* error);
// The engine's version ranges (versionMatches in the engine's core/src/packages/Package.cpp).
bool engineRangeMatches(std::string_view version, std::string_view range);
// Fetches and parses the index (blocking).
bool fetchPackageIndex(const std::string& url, std::vector<RegistryPackage>& out, std::string* error);

}  // namespace hub
