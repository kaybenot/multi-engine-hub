#pragma once
// The hub's settings (settings.json in hubConfigDir()).
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace hub {

struct HubSettings {
    std::vector<std::string> projects;      // project folders, most recently used first
    std::vector<std::string> localEngines;  // engine folders added by hand
    std::map<std::string, std::string> projectEngines;  // project folder -> engine folder chosen for it ("Open with")
    std::string enginesDir;                 // empty: defaultEnginesDir()
    std::string engineRepo;                 // "owner/name" of the engine's GitHub repository
    std::string githubToken;                // optional: raises GitHub's rate limit, reaches a private repository
    std::string packageRegistry;            // URL of the package registry's index.json; empty: kDefaultPackageRegistry
    std::string projectsLocation;           // the default parent folder of new projects
    bool showPrereleases = false;
    bool editorProjectsImported = false;    // the editor's recent projects were taken over once
    float uiScale = 1.0f;
    std::string language;                   // "en", "pl"; empty: the system's language

    HubSettings();
    bool load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;

    void addProject(const std::string& folder);  // to the front, without duplicates
    void removeProject(const std::string& folder);
    void addLocalEngine(const std::string& folder);
    void removeLocalEngine(const std::string& folder);
    std::filesystem::path enginesFolder() const;
};

// "recentProjects" of the editor's settings.json (empty when there is none)
std::vector<std::string> readEditorRecentProjects(const std::filesystem::path& editorSettings);

// one spelling per folder: absolute, normalized, without a trailing separator
std::string normalizeFolder(const std::string& folder);

}  // namespace hub
