#pragma once
// The desktop: the file manager and the recycle bin.
#include <filesystem>
#include <string>

namespace hub {

void revealInFileManager(const std::filesystem::path& path);
// Windows: to the recycle bin. Linux: `gio trash` when it is there, else deleted for good.
bool moveToTrash(const std::filesystem::path& path, std::string* error);
// Deletes the folder for good, read-only files included (git marks its objects read-only, which stops a plain
// remove_all on Windows).
bool deletePermanently(const std::filesystem::path& path, std::string* error);
// true when moveToTrash can be undone on this machine
bool trashAvailable();

}  // namespace hub
