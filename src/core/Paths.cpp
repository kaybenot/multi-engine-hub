#include "core/Paths.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace hub {
namespace fs = std::filesystem;

std::string pathToUtf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

fs::path pathFromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

const char* platformId() {
#ifdef _WIN32
    return "windows-x64";
#elif defined(__APPLE__)
    return "macos-arm64";
#else
    return "linux-x64";
#endif
}

const char* editorExeName() {
#ifdef _WIN32
    return "editor.exe";
#else
    return "editor";
#endif
}

namespace {
fs::path envPath(const char* name) {
#ifdef _WIN32
    std::wstring wname(name, name + std::char_traits<char>::length(name));
    const wchar_t* v = _wgetenv(wname.c_str());
    return v && *v ? fs::path(v) : fs::path();
#else
    const char* v = std::getenv(name);
    return v && *v ? fs::path(v) : fs::path();
#endif
}
fs::path homeDir() {
    fs::path h = envPath("HOME");
    return h.empty() ? fs::temp_directory_path() : h;
}
}  // namespace

fs::path hubConfigDir() {
#ifdef _WIN32
    fs::path base = envPath("APPDATA");
    if (base.empty()) base = fs::temp_directory_path();
    return base / "MultiEngine" / "Hub";
#elif defined(__APPLE__)
    return homeDir() / "Library" / "Application Support" / "MultiEngine" / "Hub";
#else
    fs::path base = envPath("XDG_CONFIG_HOME");
    if (base.empty()) base = homeDir() / ".config";
    return base / "MultiEngine" / "Hub";
#endif
}

fs::path defaultEnginesDir() {
#ifdef _WIN32
    fs::path base = envPath("LOCALAPPDATA");
    if (base.empty()) base = fs::temp_directory_path();
    return base / "MultiEngine" / "Engines";
#elif defined(__APPLE__)
    return homeDir() / "Library" / "Application Support" / "MultiEngine" / "Engines";
#else
    fs::path base = envPath("XDG_DATA_HOME");
    if (base.empty()) base = homeDir() / ".local" / "share";
    return base / "MultiEngine" / "Engines";
#endif
}

fs::path editorSettingsFile() {
    // SDL_GetPrefPath("MultiEngine", "Editor"): %APPDATA%\MultiEngine\Editor, ~/.local/share/MultiEngine/Editor,
    // ~/Library/Application Support/MultiEngine/Editor (macOS)
#ifdef _WIN32
    fs::path base = envPath("APPDATA");
#elif defined(__APPLE__)
    fs::path base = homeDir() / "Library" / "Application Support";
#else
    fs::path base = envPath("XDG_DATA_HOME");
    if (base.empty()) base = homeDir() / ".local" / "share";
#endif
    return base / "MultiEngine" / "Editor" / "settings.json";
}

fs::path hubCacheDir() { return defaultEnginesDir().parent_path() / "HubDownloads"; }

std::string formatSize(uint64_t bytes) {
    char buf[32];
    if (bytes >= 1024ull * 1024 * 1024) std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / (1024.0 * 1024 * 1024));
    else if (bytes >= 1024ull * 1024) std::snprintf(buf, sizeof(buf), "%.0f MB", bytes / (1024.0 * 1024));
    else std::snprintf(buf, sizeof(buf), "%.0f KB", bytes / 1024.0);
    return buf;
}

bool readTextFile(const fs::path& file, std::string& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool writeTextFileAtomic(const fs::path& file, const std::string& text) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    fs::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << text;
        if (!out.flush()) return false;
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(file, ec);
        ec.clear();
        fs::rename(tmp, file, ec);
    }
    return !ec;
}

}  // namespace hub
