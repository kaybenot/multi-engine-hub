#pragma once
// Paths as UTF-8 text (settings, UI) and the hub's folders on this machine.
#include <filesystem>
#include <string>

namespace hub {

std::string pathToUtf8(const std::filesystem::path& p);
std::filesystem::path pathFromUtf8(const std::string& s);

// "windows-x64" or "linux-x64": the platform part of engine archive names (MultiEngine-<version>-<platform>)
const char* platformId();
// name of the editor executable inside an engine's bin/ folder
const char* editorExeName();

// Where the hub keeps its settings: %APPDATA%\MultiEngine\Hub, ~/.config/MultiEngine/Hub
std::filesystem::path hubConfigDir();
// Where engines are installed by default: %LOCALAPPDATA%\MultiEngine\Engines, ~/.local/share/MultiEngine/Engines
std::filesystem::path defaultEnginesDir();
// The editor's own settings (its list of recent projects, imported on the hub's first start)
std::filesystem::path editorSettingsFile();
// A folder for downloads in progress
std::filesystem::path hubCacheDir();

// "1.4 GB", "820 MB", "12 KB"
std::string formatSize(uint64_t bytes);

bool readTextFile(const std::filesystem::path& file, std::string& out);
// writes to <file>.tmp, then renames over the file (no half-written settings after a crash)
bool writeTextFileAtomic(const std::filesystem::path& file, const std::string& text);

}  // namespace hub
