#include "core/Engines.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <nlohmann/json.hpp>
#include <regex>

#include "core/Http.h"
#include "core/Paths.h"
#include "core/Process.h"
#include "core/Sha256.h"
#include "core/Version.h"

namespace hub {
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string versionFromFile(const fs::path& file, const std::regex& pattern) {
    std::string text;
    if (!readTextFile(file, text)) return {};
    std::smatch m;
    if (std::regex_search(text, m, pattern)) return m[1].str();
    return {};
}

std::string detectVersion(const fs::path& folder) {
    static const std::regex header(R"re(kEngineVersion\s*=\s*"([0-9]+\.[0-9]+\.[0-9]+[^"]*)")re");
    static const std::regex cmake(R"re(project\(MultiEngine\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+))re");
    for (const char* rel : {"core/include/me/core/EngineVersion.h", "core/include/me/core/Version.h"})
        if (std::string v = versionFromFile(folder / rel, header); !v.empty()) return v;
    return versionFromFile(folder / "CMakeLists.txt", cmake);
}

fs::path detectEditor(const fs::path& folder) {
    std::error_code ec;
    const char* exe = editorExeName();
    // an installed engine, then the builds of a source checkout (Release before Debug: the editor to work with)
    for (const char* dir : {"bin", "build/Release/bin", "build/linux-release/bin", "build/RelWithDebInfo/bin", "build/Debug/bin", "build/linux-debug/bin"}) {
        fs::path candidate = folder / dir / exe;
        if (fs::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

bool sortEngines(const EngineInstall& a, const EngineInstall& b) {
    if (a.version != b.version) return versionLess(b.version, a.version);
    if (a.source != b.source) return a.source == EngineInstall::Source::Release;
    return a.root < b.root;
}

std::string nowIso() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

}  // namespace

std::optional<EngineInstall> detectEngine(const fs::path& folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return std::nullopt;
    EngineInstall e;
    e.root = folder;
    e.version = detectVersion(folder);
    e.editor = detectEditor(folder);
    if (e.version.empty() && e.editor.empty()) return std::nullopt;
    return e;
}

std::vector<EngineInstall> scanInstalled(const fs::path& enginesDir) {
    std::vector<EngineInstall> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(enginesDir, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string text;
        if (!readTextFile(entry.path() / kInstallMarker, text)) continue;
        const json j = json::parse(text, nullptr, false);
        if (!j.is_object()) continue;
        EngineInstall e;
        e.root = entry.path();
        e.source = EngineInstall::Source::Release;
        e.version = j.value("version", "");
        e.commit = j.value("commit", "");
        e.date = j.value("date", "");
        const std::string editor = j.value("editor", "");
        e.editor = editor.empty() ? detectEditor(e.root) : e.root / pathFromUtf8(editor);
        if (!fs::is_regular_file(e.editor, ec)) e.editor.clear();
        if (e.version.empty()) e.version = detectVersion(e.root);
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), sortEngines);
    return out;
}

std::vector<EngineInstall> allEngines(const fs::path& enginesDir, const std::vector<std::string>& localFolders) {
    std::vector<EngineInstall> out = scanInstalled(enginesDir);
    for (const std::string& f : localFolders) {
        if (auto e = detectEngine(pathFromUtf8(f))) {
            e->source = EngineInstall::Source::Local;
            out.push_back(std::move(*e));
        } else {
            EngineInstall missing;  // listed, so it can be removed from the list
            missing.root = pathFromUtf8(f);
            out.push_back(std::move(missing));
        }
    }
    std::sort(out.begin(), out.end(), sortEngines);
    return out;
}

const EngineInstall* findEngine(const std::vector<EngineInstall>& engines, const std::string& version) {
    const auto want = Version::parse(version);
    const EngineInstall* local = nullptr;
    for (const EngineInstall& e : engines) {
        const auto have = Version::parse(e.version);
        const bool same = want && have ? *want == *have : e.version == version;
        if (!same || !e.hasEditor()) continue;
        if (e.source == EngineInstall::Source::Release) return &e;
        if (!local) local = &e;
    }
    return local;
}

const EngineInstall* newestEngine(const std::vector<EngineInstall>& engines) {
    for (const EngineInstall& e : engines)  // sorted newest first
        if (e.hasEditor() && Version::parse(e.version)) return &e;
    return nullptr;
}

fs::path tarProgram() {
#ifdef _WIN32
    // System32's bsdtar reads .zip; a GNU tar from Git Bash earlier on PATH would not
    std::error_code ec;
    if (const wchar_t* root = _wgetenv(L"SystemRoot")) {
        fs::path p = fs::path(root) / "System32" / "tar.exe";
        if (fs::exists(p, ec)) return p;
    }
#endif
    return findProgram("tar");
}

bool installRelease(const EngineRelease& release, const ReleaseManifest& manifest, const fs::path& enginesDir, const fs::path& downloadDir,
                    JobStatus& status, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    const ManifestAsset* asset = manifest.find(platformId());
    if (!asset) return fail("Multi Engine " + release.version + " has no build for " + platformId());
    if (!release.archive || release.archive->name != asset->file) return fail("the release has no file " + asset->file);
    if (asset->root.empty() || asset->root.find_first_of("/\\") != std::string::npos || asset->root == "..")
        return fail("the release manifest names an invalid folder: " + asset->root);
    std::error_code ec;
    const fs::path target = enginesDir / release.version;
    if (fs::exists(target / kInstallMarker, ec)) return fail("Multi Engine " + release.version + " is already installed");

    // 1. download
    fs::create_directories(downloadDir, ec);
    const fs::path archive = downloadDir / asset->file;
    fs::path part = archive;
    part += ".part";
    status.set("Downloading " + asset->file, 0.0f);
    HttpRequest req;
    req.url = release.archive->url;
    req.cancel = &status.cancel;
    const uint64_t expected = asset->size ? asset->size : release.archive->size;
    req.progress = [&](uint64_t got, uint64_t total) {
        if (!total) total = expected;
        status.set("Downloading " + asset->file + " (" + formatSize(got) + (total ? " / " + formatSize(total) : std::string()) + ")",
                   total ? static_cast<float>(static_cast<double>(got) / static_cast<double>(total)) * 0.8f : -1.0f);
    };
    const HttpResponse r = httpDownload(req, part);
    if (!r.ok()) return fail(r.error == "cancelled" ? "cancelled" : "download failed: " + r.error);

    // 2. check
    status.set("Checking the download", 0.8f);
    if (asset->size && fs::file_size(part, ec) != asset->size) {
        fs::remove(part, ec);
        return fail("the download has the wrong size");
    }
    if (!asset->sha256.empty()) {
        const std::string sha = sha256File(part);
        if (sha != asset->sha256) {
            fs::remove(part, ec);
            return fail("the download is damaged (SHA-256 does not match the release manifest)");
        }
    }
    fs::rename(part, archive, ec);
    if (ec) return fail("cannot rename the download: " + ec.message());
    if (status.cancel) return fail("cancelled");

    // 3. unpack into a staging folder next to the target (the same drive: the final move is a rename)
    status.set("Unpacking", 0.85f);
    const fs::path staging = enginesDir / (".staging-" + release.version);
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    const fs::path tar = tarProgram();
    if (tar.empty()) return fail("tar was not found (needed to unpack the engine)");
    std::string output, startError;
    const bool zip = asset->file.size() > 4 && asset->file.compare(asset->file.size() - 4, 4, ".zip") == 0;
    const std::vector<std::string> args = {zip ? "-xf" : "-xzf", pathToUtf8(archive), "-C", pathToUtf8(staging)};
    const int code = runAndWait(tar, args, {}, &output, &startError);
    if (code != 0) {
        fs::remove_all(staging, ec);
        return fail("unpacking failed: " + (startError.empty() ? output : startError));
    }
    const fs::path unpacked = staging / pathFromUtf8(asset->root);
    if (!fs::is_directory(unpacked, ec)) {
        fs::remove_all(staging, ec);
        return fail("the archive has no folder " + asset->root);
    }

    // 4. move into place and mark
    status.set("Installing", 0.95f);
    fs::remove_all(target, ec);  // a half-finished earlier attempt (no marker)
    fs::rename(unpacked, target, ec);
    if (ec) {
        fs::remove_all(staging, ec);
        return fail("cannot move the engine into " + pathToUtf8(target) + ": " + ec.message());
    }
    fs::remove_all(staging, ec);
    const json marker = {{"version", release.version},       {"tag", release.tag},   {"commit", manifest.commit}, {"date", manifest.date},
                         {"platform", asset->platform},      {"editor", asset->editor}, {"packageAbi", manifest.packageAbi},
                         {"installedAt", nowIso()}};
    if (!writeTextFileAtomic(target / kInstallMarker, marker.dump(2) + "\n")) return fail("cannot write " + pathToUtf8(target / kInstallMarker));
    fs::remove(archive, ec);
    status.set("Installed", 1.0f);
    return true;
}

bool uninstallEngine(const EngineInstall& engine, const fs::path& enginesDir, std::string* error) {
    std::error_code ec;
    if (engine.source != EngineInstall::Source::Release || !fs::exists(engine.root / kInstallMarker, ec)) {
        if (error) *error = "only engines the hub installed can be removed (a local folder is only taken off the list)";
        return false;
    }
    // never anything outside the engines folder
    const fs::path root = fs::weakly_canonical(engine.root, ec);
    const fs::path base = fs::weakly_canonical(enginesDir, ec);
    const fs::path rel = root.lexically_relative(base);
    if (rel.empty() || *rel.begin() == ".." || rel == ".") {
        if (error) *error = "the engine is not inside the engines folder";
        return false;
    }
    // renamed first: a half-deleted folder never looks like an installed engine
    fs::path doomed = enginesDir / (".removing-" + engine.root.filename().string());
    fs::remove_all(doomed, ec);
    fs::rename(engine.root, doomed, ec);
    if (ec) {
        if (error) *error = "cannot remove " + pathToUtf8(engine.root) + ": " + ec.message() + " (is its editor still open?)";
        return false;
    }
    fs::remove_all(doomed, ec);
    if (ec && error) *error = "removed from the list, but some files stayed in " + pathToUtf8(doomed) + ": " + ec.message();
    return true;
}

std::string engineSourceUrl(const std::string& repo) {
    return "https://github.com/" + repo + ".git";
}

std::string engineSourceFolderName(const std::string& version) {
    return "multi-engine-" + version;
}

std::vector<std::string> engineSourceCloneArgs(const std::string& url, const std::string& version, const std::string& folder) {
    // the whole history (not --depth 1): the clone is for changing the engine and making pull requests
    return {"clone", "--branch", "v" + version, "--", url, folder};
}

}  // namespace hub
