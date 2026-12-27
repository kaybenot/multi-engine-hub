#pragma once
// Game projects: a folder with a <name>.meproject file (JSON: name, engineVersion, startupScene).
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace hub {

struct ProjectInfo {
    std::string folder;         // as listed in the settings
    std::string name;           // the .meproject's name, else the folder's name
    std::string engineVersion;  // engine the project was last saved with
    bool exists = false;        // the folder still has a .meproject
    bool git = false;
    std::time_t modified = 0;   // newest change of its files (0: unknown)
};

ProjectInfo readProject(const std::string& folder);
std::filesystem::path findProjectFile(const std::filesystem::path& folder);
// "2027-01-10 14:32"
std::string formatTime(std::time_t t);

enum class GameType { Multiplayer, Singleplayer, Both };
const char* gameTypeName(GameType type);  // as `editor --game-type` takes it

// A project name becomes a folder name: no path separators or characters Windows refuses in file names.
bool validProjectName(const std::string& name);

// The settings a new project can start with, by the kind of game: read from the engine that makes it
// (templates/project-presets.json, engine 0.10.0 and newer; empty for older ones, which take no --preset).
struct ProjectPreset {
    std::string id;    // as `editor --preset` takes it
    std::string name;  // in `language`, when the engine's editor is translated to it (editor/locales/<language>.json)
    std::string what;  // one line about it, translated the same way
};
std::vector<ProjectPreset> projectPresets(const std::filesystem::path& engineRoot, const std::string& language);

// The editor's arguments: open a project, or create one (`editor --create-project`, engine 0.4.0 and newer).
// preset: an id of projectPresets(); empty: the argument is left out.
std::vector<std::string> openProjectArgs(const std::filesystem::path& folder);
std::vector<std::string> createProjectArgs(const std::filesystem::path& parent, const std::string& name, GameType type, bool git, const std::string& preset = {});

}  // namespace hub
