#include "core/Settings.h"

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>

#include "core/Paths.h"
#include "core/Releases.h"

namespace hub {
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
bool sameFolder(const std::string& a, const std::string& b) {
#ifdef _WIN32
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
#else
    return a == b;
#endif
}
std::vector<std::string> strings(const json& j, const char* key) {
    std::vector<std::string> out;
    if (auto it = j.find(key); it != j.end() && it->is_array())
        for (const json& v : *it)
            if (v.is_string() && !v.get<std::string>().empty()) out.push_back(v.get<std::string>());
    return out;
}
}  // namespace

std::string normalizeFolder(const std::string& folder) {
    if (folder.empty()) return folder;
    std::error_code ec;
    fs::path p = fs::absolute(pathFromUtf8(folder), ec).lexically_normal();
    std::string s = pathToUtf8(p.make_preferred());
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\') && !(s.size() == 3 && s[1] == ':')) s.pop_back();
    return s;
}

HubSettings::HubSettings() : engineRepo(kDefaultEngineRepo) {}

bool HubSettings::load(const fs::path& file) {
    std::string text;
    if (!readTextFile(file, text)) return false;
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object()) return false;
    projects = strings(j, "projects");
    localEngines = strings(j, "localEngines");
    projectEngines.clear();
    if (auto it = j.find("projectEngines"); it != j.end() && it->is_object())
        for (auto& [k, v] : it->items())
            if (v.is_string()) projectEngines[k] = v.get<std::string>();
    enginesDir = j.value("enginesDir", "");
    engineRepo = j.value("engineRepo", std::string(kDefaultEngineRepo));
    if (engineRepo.empty()) engineRepo = kDefaultEngineRepo;
    githubToken = j.value("githubToken", "");
    packageRegistry = j.value("packageRegistry", "");
    projectsLocation = j.value("projectsLocation", "");
    showPrereleases = j.value("showPrereleases", false);
    editorProjectsImported = j.value("editorProjectsImported", false);
    uiScale = std::clamp(j.value("uiScale", 1.0f), 0.5f, 3.0f);
    language = j.value("language", "");
    return true;
}

bool HubSettings::save(const fs::path& file) const {
    json j = {{"projects", projects},
              {"localEngines", localEngines},
              {"projectEngines", projectEngines},
              {"enginesDir", enginesDir},
              {"engineRepo", engineRepo},
              {"githubToken", githubToken},
              {"packageRegistry", packageRegistry},
              {"projectsLocation", projectsLocation},
              {"showPrereleases", showPrereleases},
              {"editorProjectsImported", editorProjectsImported},
              {"uiScale", uiScale},
              {"language", language}};
    return writeTextFileAtomic(file, j.dump(2) + "\n");
}

void HubSettings::addProject(const std::string& folder) {
    const std::string f = normalizeFolder(folder);
    if (f.empty()) return;
    std::erase_if(projects, [&](const std::string& p) { return sameFolder(normalizeFolder(p), f); });  // (its engine choice stays)
    projects.insert(projects.begin(), f);
}

void HubSettings::removeProject(const std::string& folder) {
    const std::string f = normalizeFolder(folder);
    std::erase_if(projects, [&](const std::string& p) { return sameFolder(normalizeFolder(p), f); });
    for (auto it = projectEngines.begin(); it != projectEngines.end();)
        it = sameFolder(normalizeFolder(it->first), f) ? projectEngines.erase(it) : std::next(it);
}

void HubSettings::addLocalEngine(const std::string& folder) {
    const std::string f = normalizeFolder(folder);
    if (f.empty()) return;
    for (const std::string& e : localEngines)
        if (sameFolder(normalizeFolder(e), f)) return;
    localEngines.push_back(f);
}

void HubSettings::removeLocalEngine(const std::string& folder) {
    const std::string f = normalizeFolder(folder);
    std::erase_if(localEngines, [&](const std::string& e) { return sameFolder(normalizeFolder(e), f); });
}

fs::path HubSettings::enginesFolder() const { return enginesDir.empty() ? defaultEnginesDir() : pathFromUtf8(enginesDir); }

std::vector<std::string> readEditorRecentProjects(const fs::path& editorSettings) {
    std::string text;
    if (!readTextFile(editorSettings, text)) return {};
    const json j = json::parse(text, nullptr, false);
    return j.is_object() ? strings(j, "recentProjects") : std::vector<std::string>{};
}

}  // namespace hub
