#include "core/Shell.h"

#include <thread>

#include "core/Paths.h"
#include "core/Process.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace hub {
namespace fs = std::filesystem;

bool deletePermanently(const fs::path& path, std::string* error) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(path, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_symlink(ec)) continue;
        fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ec);
        ec.clear();
    }
    ec.clear();
    fs::remove_all(path, ec);
    if (ec) {
        if (error) *error = "cannot delete " + pathToUtf8(path) + ": " + ec.message() + " (is a file of it still open?)";
        return false;
    }
    return true;
}

#ifdef _WIN32
void revealInFileManager(const fs::path& path) {
    std::error_code ec;
    const fs::path p = fs::absolute(path, ec).lexically_normal().make_preferred();
    if (fs::is_directory(p, ec)) ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else {
        const std::wstring args = L"/select,\"" + p.wstring() + L"\"";
        ShellExecuteW(nullptr, nullptr, L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

bool moveToTrash(const fs::path& path, std::string* error) {
    std::error_code ec;
    std::wstring from = fs::absolute(path, ec).lexically_normal().make_preferred().wstring();
    from.push_back(L'\0');
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    const int rc = SHFileOperationW(&op);
    if (rc != 0 || op.fAnyOperationsAborted) {
        if (error) *error = "the folder could not be moved to the recycle bin (" + std::to_string(rc) + ")";
        return false;
    }
    return true;
}

bool trashAvailable() { return true; }
#else
void revealInFileManager(const fs::path& path) {
    std::error_code ec;
    const fs::path dir = fs::is_directory(path, ec) ? path : path.parent_path();
    const fs::path opener = findProgram("xdg-open");
    if (opener.empty()) return;
    // waited for on a thread of its own, so no finished process is left behind
    std::thread([opener, dir] { runAndWait(opener, {pathToUtf8(dir)}, {}, nullptr); }).detach();
}

bool trashAvailable() { return !findProgram("gio").empty(); }

bool moveToTrash(const fs::path& path, std::string* error) {
    if (const fs::path gio = findProgram("gio"); !gio.empty()) {
        std::string output;
        if (runAndWait(gio, {"trash", pathToUtf8(path)}, {}, &output) == 0) return true;
    }
    return deletePermanently(path, error);
}
#endif

}  // namespace hub
