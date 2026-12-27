#include "core/Projects.h"

#include <chrono>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>

#include "core/Paths.h"

namespace hub {
namespace fs = std::filesystem;

fs::path findProjectFile(const fs::path& folder) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec))
        if (entry.path().extension() == ".meproject" && entry.is_regular_file(ec)) return entry.path();
    return {};
}

namespace {
std::time_t toTimeT(fs::file_time_type t) {
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::system_clock::to_time_t(sys);
}

// the newest file time under the folders a user edits (bounded: a huge project costs at most this many entries)
std::time_t lastChange(const fs::path& root, const fs::path& projectFile) {
    std::error_code ec;
    fs::file_time_type newest = fs::last_write_time(projectFile, ec);
    size_t budget = 20000;
    for (const char* sub : {"Assets", "Scripts", "ProjectSettings", "Audio"}) {
        for (auto it = fs::recursive_directory_iterator(root / sub, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator() && budget > 0; it.increment(ec), --budget) {
            const std::string name = it->path().filename().string();
            if (it->is_directory(ec) && (name == "bin" || name == "obj")) {
                it.disable_recursion_pending();
                continue;
            }
            const auto t = it->last_write_time(ec);
            if (!ec && t > newest) newest = t;
        }
        ec.clear();
    }
    return toTimeT(newest);
}
}  // namespace

ProjectInfo readProject(const std::string& folder) {
    ProjectInfo p;
    p.folder = folder;
    const fs::path root = pathFromUtf8(folder);
    p.name = pathToUtf8(root.filename());
    std::error_code ec;
    p.git = fs::exists(root / ".git", ec);
    const fs::path file = findProjectFile(root);
    if (file.empty()) return p;
    std::string text;
    if (!readTextFile(file, text)) return p;
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return p;
    p.exists = true;
    p.name = j.value("name", pathToUtf8(file.stem()));
    p.engineVersion = j.value("engineVersion", "");
    p.modified = lastChange(root, file);
    return p;
}

std::string formatTime(std::time_t t) {
    if (t == 0) return {};
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    return buf;
}

const char* gameTypeName(GameType type) {
    switch (type) {
        case GameType::Singleplayer: return "singleplayer";
        case GameType::Both: return "both";
        default: return "multiplayer";
    }
}

bool validProjectName(const std::string& name) {
    if (name.empty() || name == "." || name == ".." || name.back() == '.' || name.back() == ' ' || name.front() == ' ') return false;
    for (unsigned char c : name)
        if (c < 32 || std::strchr("<>:\"/\\|?*", c)) return false;
    return true;
}

std::vector<ProjectPreset> projectPresets(const fs::path& engineRoot, const std::string& language) {
    const auto read = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return in ? nlohmann::json::parse(in, nullptr, false) : nlohmann::json();
    };
    const auto text = [](const nlohmann::json& j, const std::string& key) {
        const auto it = j.is_object() ? j.find(key) : j.end();
        return j.is_object() && it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    std::vector<ProjectPreset> out;
    const nlohmann::json file = read(engineRoot / "templates" / "project-presets.json");
    if (!file.is_object() || !file.contains("presets") || !file["presets"].is_array()) return out;
    const nlohmann::json locale = language == "en" ? nlohmann::json() : read(engineRoot / "editor" / "locales" / (language + ".json"));
    const nlohmann::json strings = locale.is_object() ? locale.value("strings", nlohmann::json::object()) : nlohmann::json::object();
    const auto translated = [&](const std::string& english) {
        const std::string t = text(strings, english);
        return t.empty() ? english : t;
    };
    for (const nlohmann::json& p : file["presets"]) {
        const std::string id = text(p, "id"), name = text(p, "name");
        if (!id.empty() && !name.empty()) out.push_back({id, translated(name), translated(text(p, "what"))});
    }
    return out;
}

std::vector<std::string> openProjectArgs(const fs::path& folder) { return {"--project", pathToUtf8(folder)}; }

std::vector<std::string> createProjectArgs(const fs::path& parent, const std::string& name, GameType type, bool git, const std::string& preset) {
    std::vector<std::string> args = {"--create-project", pathToUtf8(parent), "--name", name, "--game-type", gameTypeName(type)};
    if (!preset.empty()) args.insert(args.end(), {"--preset", preset});
    if (git) args.push_back("--git");
    return args;
}

}  // namespace hub
