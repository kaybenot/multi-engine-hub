#pragma once
// The desktop: the file manager and the recycle bin.
#include <filesystem>
#include <string>

namespace hub {

void revealInFileManager(const std::filesystem::path& path);
// Windows: to the recycle bin. Linux: `gio trash` when it is there, else deleted for good.
bool moveToTrash(const std::filesystem::path& path, std::string* error);
// true when moveToTrash can be undone on this machine
bool trashAvailable();

}  // namespace hub
