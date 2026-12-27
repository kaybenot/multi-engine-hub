// Tests of the hub's logic (no UI, no network: downloads use file:// URLs).
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "core/Engines.h"
#include "core/Packages.h"
#include "core/Paths.h"
#include "core/Process.h"
#include "core/Projects.h"
#include "core/Releases.h"
#include "core/Settings.h"
#include "core/Shell.h"
#include "core/Sha256.h"
#include "core/Version.h"

namespace fs = std::filesystem;
using namespace hub;

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(cond)                                                                \
    do {                                                                           \
        ++g_checks;                                                                \
        if (!(cond)) {                                                             \
            ++g_failed;                                                            \
            std::printf("  FAILED: %s (%s:%d)\n", #cond, __FILE__, __LINE__);      \
        }                                                                          \
    } while (0)

struct TestCase {
    const char* name;
    std::function<void()> run;
};
std::vector<TestCase>& tests() {
    static std::vector<TestCase> t;
    return t;
}
struct Register {
    Register(const char* name, std::function<void()> fn) { tests().push_back({name, std::move(fn)}); }
};
#define TEST(name)                         \
    static void name();                    \
    static Register reg_##name(#name, name); \
    static void name()

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

struct TempDir {
    fs::path path;
    TempDir() {
        static int n = 0;
        path = fs::temp_directory_path() / ("hub-test-" + std::to_string(++n) + "-" + std::to_string(reinterpret_cast<uintptr_t>(this) & 0xffff));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::string fileUrl(const fs::path& p) {
    std::string s = pathToUtf8(fs::absolute(p));
    for (char& c : s)
        if (c == '\\') c = '/';
    return s.front() == '/' ? "file://" + s : "file:///" + s;
}

// an engine folder as an archive holds it: core/include/me/core/EngineVersion.h + bin/editor
void makeEngineFolder(const fs::path& root, const std::string& version, const char* editorDir = "bin") {
    writeFile(root / "core/include/me/core/EngineVersion.h", "inline constexpr const char* kEngineVersion = \"" + version + "\";\n");
    writeFile(root / editorDir / editorExeName(), "editor");
}
}  // namespace

TEST(versions) {
    CHECK(Version::parse("0.5.0").has_value());
    CHECK(Version::parse("v1.2.3")->str() == "1.2.3");
    CHECK(Version::parse("1.2.3-rc.1")->suffix == "rc.1");
    CHECK(!Version::parse("1.2"));
    CHECK(!Version::parse("hub-v0.1.0"));
    CHECK(!Version::parse("1.2.3-"));
    CHECK(versionLess("0.4.0", "0.5.0"));
    CHECK(versionLess("0.9.0", "0.10.0"));
    CHECK(versionLess("0.5.0-rc.1", "0.5.0"));
    CHECK(!versionLess("0.5.0", "0.5.0"));
    CHECK(versionLess("not a version", "0.1.0"));
}

TEST(sha256) {
    CHECK(Sha256().hexDigest() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    Sha256 a;
    a.update("abc");
    CHECK(a.hexDigest() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Sha256 b;  // fed in pieces across the 64-byte block boundary
    const std::string s = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    b.update(s.substr(0, 10));
    b.update(s.substr(10));
    CHECK(b.hexDigest() == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    TempDir t;
    writeFile(t.path / "a.txt", "abc");
    CHECK(sha256File(t.path / "a.txt") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256File(t.path / "missing").empty());
}

TEST(parse_releases_order) {
    std::string text;
    readTextFile(fs::path(HUB_TEST_DATA) / "releases.json", text);
    std::vector<EngineRelease> rel;
    CHECK(parseReleases(text, "linux-x64", rel, nullptr));
    if (rel.size() != 3) return;
    CHECK(rel[0].version == "0.5.1-rc.1");
    CHECK(rel[0].prerelease);
    CHECK(!rel[0].archive);
    CHECK(rel[1].version == "0.5.0");
    CHECK(rel[1].title == "Multi Engine 0.5.0");
    CHECK(rel[1].notes == "- Faster builds (#8)");
    CHECK(rel[1].archive && rel[1].archive->name == "MultiEngine-0.5.0-linux-x64.tar.gz" && rel[1].archive->size == 900);
    CHECK(rel[1].manifest.url == "https://example.com/m.json");
    CHECK(rel[2].version == "0.4.0");
    CHECK(!rel[2].archive);  // built for Windows only
    std::vector<EngineRelease> win;
    parseReleases(text, "windows-x64", win, nullptr);
    CHECK(win.size() == 3 && win[2].archive && win[2].archive->url == "https://example.com/w4.zip");
    std::string error;
    CHECK(!parseReleases(R"({"message":"API rate limit exceeded"})", "linux-x64", rel, &error));
    CHECK(error.find("rate limit") != std::string::npos);
}

TEST(parse_manifest) {
    const std::string text = R"({"schema":1,"version":"0.5.0","tag":"v0.5.0","commit":"abc","packageAbi":14,
        "assets":[{"platform":"windows-x64","file":"MultiEngine-0.5.0-windows-x64.zip","root":"MultiEngine-0.5.0-windows-x64","size":3,"sha256":"ff","editor":"bin/editor.exe"},
                  {"platform":"linux-x64","file":"MultiEngine-0.5.0-linux-x64.tar.gz","size":4}],"future":"ignored"})";
    ReleaseManifest m;
    std::string error;
    CHECK(parseManifest(text, m, &error));
    CHECK(m.version == "0.5.0" && m.packageAbi == 14 && m.assets.size() == 2);
    CHECK(m.find("windows-x64") && m.find("windows-x64")->editor == "bin/editor.exe");
    CHECK(m.find("linux-x64") && m.find("linux-x64")->root == "MultiEngine-0.5.0-linux-x64");
    CHECK(!m.find("macos-arm64"));
    CHECK(!parseManifest(R"({"schema":2,"version":"1.0.0"})", m, &error));
    CHECK(error.find("newer Multi Engine Hub") != std::string::npos);
    CHECK(!parseManifest("not json", m, &error));
}

TEST(settings) {
    TempDir t;
    HubSettings s;
    CHECK(s.engineRepo == kDefaultEngineRepo);
    s.addProject(pathToUtf8(t.path / "a"));
    s.addProject(pathToUtf8(t.path / "b"));
    s.addProject(pathToUtf8(t.path / "a") + "/");  // the same folder again: to the front, once
    CHECK(s.projects.size() == 2);
    CHECK(s.projects[0] == normalizeFolder(pathToUtf8(t.path / "a")));
    s.projectEngines[s.projects[0]] = "/engines/x";
    s.addProject(s.projects[1]);  // opened again: to the front, its engine choice kept
    CHECK(s.projectEngines.size() == 1);
    s.addProject(s.projects[1]);
    s.addLocalEngine(pathToUtf8(t.path / "engine"));
    s.addLocalEngine(pathToUtf8(t.path / "engine"));
    CHECK(s.localEngines.size() == 1);
    s.githubToken = "tok";
    s.showPrereleases = true;
    CHECK(s.save(t.path / "settings.json"));
    HubSettings l;
    CHECK(l.load(t.path / "settings.json"));
    CHECK(l.projects == s.projects && l.localEngines == s.localEngines && l.githubToken == "tok" && l.showPrereleases);
    CHECK(l.projectEngines.size() == 1);
    l.removeProject(s.projects[0]);
    CHECK(l.projects.size() == 1 && l.projectEngines.empty());
    CHECK(!l.load(t.path / "missing.json"));
    writeFile(t.path / "editor.json", R"({"recentProjects":["D:/games/One","D:/games/Two"],"language":"pl"})");
    const auto recent = readEditorRecentProjects(t.path / "editor.json");
    CHECK(recent.size() == 2 && recent[1] == "D:/games/Two");
    CHECK(readEditorRecentProjects(t.path / "none.json").empty());
}

TEST(projects) {
    TempDir t;
    const fs::path p = t.path / "MyGame";
    writeFile(p / "MyGame.meproject", R"({"name":"My Game","engineVersion":"0.4.0","startupScene":""})");
    writeFile(p / "Assets/Scenes/Main.scene", "{}");
    fs::create_directories(p / ".git");
    ProjectInfo info = readProject(pathToUtf8(p));
    CHECK(info.exists && info.name == "My Game" && info.engineVersion == "0.4.0" && info.git);
    CHECK(info.modified > 0);
    CHECK(!formatTime(info.modified).empty());
    ProjectInfo missing = readProject(pathToUtf8(t.path / "Gone"));
    CHECK(!missing.exists && missing.name == "Gone");
    CHECK(validProjectName("My Game 2"));
    CHECK(!validProjectName(""));
    CHECK(!validProjectName("a/b"));
    CHECK(!validProjectName("x:"));
    CHECK(!validProjectName("trailing."));
    const auto args = createProjectArgs(t.path, "Space Game", GameType::Both, true);
    CHECK(args.size() == 7 && args[0] == "--create-project" && args[3] == "Space Game" && args[5] == "both" && args[6] == "--git");
    CHECK(openProjectArgs(p)[0] == "--project");
    const auto withPreset = createProjectArgs(t.path, "Space Game", GameType::Both, false, "realistic");
    CHECK(withPreset.size() == 8 && withPreset[6] == "--preset" && withPreset[7] == "realistic");
}

TEST(project_presets) {
    TempDir t;
    CHECK(projectPresets(t.path, "pl").empty());  // an older engine
    writeFile(t.path / "templates/project-presets.json",
              R"({"presets":[{"id":"standard","name":"Most games","what":"Balanced.","when":"x"},{"id":"light","name":"Browser","what":"Cheap.","settings":{}},{"name":"no id"},7]})");
    writeFile(t.path / "editor/locales/pl.json", R"({"code":"pl","strings":{"Most games":"Większość gier","Cheap.":"Tanie."}})");
    const auto english = projectPresets(t.path, "en");
    CHECK(english.size() == 2 && english[0].id == "standard" && english[0].name == "Most games" && english[1].what == "Cheap.");
    const auto polish = projectPresets(t.path, "pl");
    CHECK(polish.size() == 2 && polish[0].name == "Większość gier" && polish[0].what == "Balanced." && polish[1].what == "Tanie.");
    CHECK(projectPresets(t.path, "de").size() == 2);
    writeFile(t.path / "templates/project-presets.json", "{ broken");
    CHECK(projectPresets(t.path, "en").empty());
}

TEST(detect_engines) {
    TempDir t;
    makeEngineFolder(t.path / "installed", "0.5.0");
    makeEngineFolder(t.path / "checkout", "0.6.0-dev", "build/Release/bin");
    writeFile(t.path / "unbuilt/CMakeLists.txt", "project(MultiEngine VERSION 0.7.0 LANGUAGES C CXX)\n");
    fs::create_directories(t.path / "empty");
    auto a = detectEngine(t.path / "installed");
    CHECK(a && a->version == "0.5.0" && a->editor == t.path / "installed/bin" / editorExeName());
    auto b = detectEngine(t.path / "checkout");
    CHECK(b && b->version == "0.6.0-dev" && b->hasEditor());
    auto c = detectEngine(t.path / "unbuilt");
    CHECK(c && c->version == "0.7.0" && !c->hasEditor());
    CHECK(!detectEngine(t.path / "empty"));
    CHECK(!detectEngine(t.path / "nothing"));

    // installed releases are marked; a local folder of the same version comes second
    const fs::path engines = t.path / "Engines";
    makeEngineFolder(engines / "0.5.0", "0.5.0");
    writeFile(engines / "0.5.0" / kInstallMarker, R"({"version":"0.5.0","editor":"bin/)" + std::string(editorExeName()) + R"("})");
    makeEngineFolder(engines / "stray", "0.1.0");  // no marker: not one of ours
    const auto all = allEngines(engines, {pathToUtf8(t.path / "installed"), pathToUtf8(t.path / "checkout"), pathToUtf8(t.path / "gone")});
    CHECK(all.size() == 4);
    const EngineInstall* e = findEngine(all, "0.5.0");
    CHECK(e && e->source == EngineInstall::Source::Release && e->root == engines / "0.5.0");
    CHECK(findEngine(all, "v0.6.0-dev") && findEngine(all, "0.6.0-dev")->source == EngineInstall::Source::Local);
    CHECK(!findEngine(all, "0.9.0"));
    CHECK(newestEngine(all) && newestEngine(all)->version == "0.6.0-dev");
}

TEST(install_release) {
    TempDir t;
    const std::string version = "0.9.0";
    const std::string root = "MultiEngine-" + version + "-" + platformId();
#ifdef _WIN32
    const std::string file = root + ".zip";
    const std::vector<std::string> packArgs = {"-a", "-c", "-f"};
#else
    const std::string file = root + ".tar.gz";
    const std::vector<std::string> packArgs = {"-czf"};
#endif
    makeEngineFolder(t.path / "src" / root, version);
    writeFile(t.path / "src" / root / "templates/project/AGENTS.md", "x");
    fs::create_directories(t.path / "server");
    std::vector<std::string> args = packArgs;
    args.push_back(pathToUtf8(t.path / "server" / file));
    args.insert(args.end(), {"-C", pathToUtf8(t.path / "src"), root});
    std::string output;
    CHECK(runAndWait(tarProgram(), args, {}, &output) == 0);
    const fs::path archive = t.path / "server" / file;
    CHECK(fs::exists(archive));

    EngineRelease rel;
    rel.version = version;
    rel.tag = "v" + version;
    rel.archive = ReleaseAsset{file, fileUrl(archive), fs::file_size(archive)};
    ReleaseManifest m;
    m.schema = 1;
    m.version = version;
    m.commit = "abc";
    m.packageAbi = 14;
    m.assets.push_back({platformId(), file, root, sha256File(archive), std::string("bin/") + editorExeName(), fs::file_size(archive)});

    const fs::path engines = t.path / "Engines";
    // a damaged download is refused
    {
        ReleaseManifest bad = m;
        bad.assets[0].sha256 = std::string(64, '0');
        JobStatus status;
        std::string error;
        CHECK(!installRelease(rel, bad, engines, t.path / "dl", status, &error));
        CHECK(error.find("SHA-256") != std::string::npos);
        CHECK(scanInstalled(engines).empty());
    }
    JobStatus status;
    std::string error;
    const bool ok = installRelease(rel, m, engines, t.path / "dl", status, &error);
    if (!ok) std::printf("  install: %s\n", error.c_str());
    CHECK(ok);
    CHECK(status.fraction() == 1.0f);
    const auto installed = scanInstalled(engines);
    CHECK(installed.size() == 1);
    if (installed.size() == 1) {
        CHECK(installed[0].version == version && installed[0].commit == "abc" && installed[0].hasEditor());
        CHECK(fs::exists(installed[0].root / "templates/project/AGENTS.md"));
        // twice: refused
        CHECK(!installRelease(rel, m, engines, t.path / "dl", status, &error));
        CHECK(error.find("already installed") != std::string::npos);
        CHECK(uninstallEngine(installed[0], engines, &error));
        CHECK(scanInstalled(engines).empty());
        CHECK(!fs::exists(engines / version));
    }
    CHECK(!fs::exists(t.path / "dl" / file));  // the archive is removed after installing
    // a manifest without this platform
    ReleaseManifest other = m;
    other.assets[0].platform = "amiga-m68k";
    CHECK(!installRelease(rel, other, engines, t.path / "dl", status, &error));
    CHECK(error.find("no build for") != std::string::npos);
    // a local engine is never deleted
    EngineInstall local;
    local.root = t.path / "src" / root;
    CHECK(!uninstallEngine(local, engines, &error));
    CHECK(fs::exists(local.root));
}

TEST(delete_permanently) {
    TempDir t;
    const fs::path p = t.path / "Game";
    writeFile(p / "Game.meproject", "{}");
    writeFile(p / ".git/objects/ab/cdef", "object");
    fs::permissions(p / ".git/objects/ab/cdef", fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    std::string error;
    CHECK(deletePermanently(p, &error));
    CHECK(!fs::exists(p));
    CHECK(fs::exists(t.path));
}

TEST(engine_source) {
    CHECK(engineSourceUrl("kaybenot/multi-engine") == "https://github.com/kaybenot/multi-engine.git");
    CHECK(engineSourceFolderName("0.5.0") == "multi-engine-0.5.0");
    const auto args = engineSourceCloneArgs("URL", "0.5.0", "DIR");
    CHECK((args == std::vector<std::string>{"clone", "--branch", "v0.5.0", "--", "URL", "DIR"}));

    // a real clone of a tagged engine repository (skipped without git)
    const fs::path git = findProgram("git");
    if (git.empty()) return;
    TempDir t;
    const fs::path repo = t.path / "engine";
    makeEngineFolder(repo, "0.5.0");
    fs::remove_all(repo / "bin");
    std::string output, error;
    const std::string r = pathToUtf8(repo);
    const std::vector<std::string> id = {"-C", r, "-c", "user.name=t", "-c", "user.email=t@example.com"};
    auto gitIn = [&](std::vector<std::string> more) {
        std::vector<std::string> a = id;
        a.insert(a.end(), more.begin(), more.end());
        return runAndWait(git, a, {}, &output, &error);
    };
    CHECK(runAndWait(git, {"init", "-q", r}, {}, &output, &error) == 0);
    CHECK(gitIn({"add", "-A"}) == 0);
    CHECK(gitIn({"commit", "-q", "-m", "0.5.0"}) == 0);
    CHECK(gitIn({"tag", "v0.5.0"}) == 0);
    writeFile(repo / "core/include/me/core/EngineVersion.h", "inline constexpr const char* kEngineVersion = \"0.6.0\";\n");
    CHECK(gitIn({"commit", "-q", "-am", "0.6.0"}) == 0);
    const fs::path clone = t.path / engineSourceFolderName("0.5.0");
    CHECK(runAndWait(git, engineSourceCloneArgs(r, "0.5.0", pathToUtf8(clone)), {}, &output, &error) == 0);
    auto e = detectEngine(clone);
    CHECK(e && e->version == "0.5.0" && !e->hasEditor());
}

TEST(package_registry) {
    // the engine's version ranges
    CHECK(engineRangeMatches("0.5.3", "^0.5.0"));
    CHECK(!engineRangeMatches("0.6.0", "^0.5.0"));  // 0.x: a minor version may break packages
    CHECK(engineRangeMatches("1.4.0", "^1.2.0") && !engineRangeMatches("2.0.0", "^1.2.0"));
    CHECK(engineRangeMatches("0.6.0", "0.5.0") && engineRangeMatches("0.6.0", ">=0.5.0") && !engineRangeMatches("0.4.9", "0.5.0"));
    CHECK(engineRangeMatches("0.5.9", "~0.5.1") && !engineRangeMatches("0.6.0", "~0.5.1"));
    CHECK(engineRangeMatches("0.5.0-dev", "^0.5.0"));  // a source checkout's version counts as the release
    CHECK(engineRangeMatches("9.9.9", "") && engineRangeMatches("9.9.9", "*"));
    CHECK(!engineRangeMatches("not a version", "^0.5.0"));

    const std::string index = R"({
        "schema": 1,
        "revokedKeys": [ { "key": "ed25519:AB", "date": "2026-12-23", "reason": "The secret key leaked." }, 7, { "date": "2026-12-23" } ],
        "packages": [
            { "id": "com.example.leaked", "displayName": "Leaked", "publicKey": "ed25519:ab", "versions": [ { "version": "1.0.0" } ] },
            { "id": "com.example.zeta", "displayName": "Zeta", "category": "Audio", "publicKey": "ed25519:00",
              "keywords": ["sound", 4], "repository": "https://github.com/example/zeta",
              "versions": [ { "version": "1.2.0", "engine": "^0.5.0", "url": "https://github.com/example/zeta/releases/download/v1.2.0/z.tar.gz" },
                            { "version": "1.10.0", "engine": "^0.6.0", "url": "https://github.com/example/zeta/releases/download/v1.10.0/z.tar.gz" } ] },
            { "id": "old.git", "name": "Alpha", "version": "0.3.0", "git": "https://github.com/example/alpha.git" },
            { "id": "com.example.zeta", "displayName": "Duplicate", "versions": [ { "version": "9.0.0" } ] },
            { "id": "no.versions", "versions": [] },
            { "displayName": "No id" }
        ] })";
    std::vector<RegistryPackage> list;
    std::string error;
    CHECK(parsePackageIndex(index, list, &error));
    CHECK(list.size() == 3);
    if (list.size() == 3) {
        CHECK(list[0].displayName == "Alpha" && list[1].displayName == "Leaked" && list[2].displayName == "Zeta");  // by name
        CHECK(list[1].keyRevoked && list[1].revokedDate == "2026-12-23" && list[1].revokedReason == "The secret key leaked.");
        CHECK(!list[0].keyRevoked && !list[2].keyRevoked);  // no key; another key
        CHECK(list[0].repository == "https://github.com/example/alpha.git" && list[0].versions.size() == 1);
        const RegistryPackage& z = list[2];
        CHECK(z.versions.size() == 2 && z.versions[0].version == "1.10.0");  // newest first, by number
        CHECK(z.keywords.size() == 1 && z.publicKey == "ed25519:00" && z.category == "Audio");
        CHECK(z.newestFor({"0.5.2"}) && z.newestFor({"0.5.2"})->version == "1.2.0");
        CHECK(z.newestFor({"0.5.2", "0.6.1"}) && z.newestFor({"0.5.2", "0.6.1"})->version == "1.10.0");
        CHECK(!z.newestFor({"0.4.0"}));
        CHECK(!z.newestFor({}));
        CHECK(list[0].newestFor({"0.1.0"}));  // no engine range: any engine
    }
    CHECK(!parsePackageIndex(R"([1, 2])", list, &error) && !error.empty());
    CHECK(!parsePackageIndex("not json", list, &error));

    TempDir t;
    writeFile(t.path / "index.json", index);
    std::vector<RegistryPackage> fetched;
    CHECK(fetchPackageIndex(fileUrl(t.path / "index.json"), fetched, &error) && fetched.size() == 3);
    CHECK(!fetchPackageIndex(fileUrl(t.path / "missing.json"), fetched, &error));
}

TEST(processes) {
    CHECK(quoteWindowsArg("simple") == "simple");
    CHECK(quoteWindowsArg("with space") == "\"with space\"");
    CHECK(quoteWindowsArg("") == "\"\"");
    CHECK(quoteWindowsArg(R"(C:\dir with space\)") == R"("C:\dir with space\\")");
    CHECK(quoteWindowsArg(R"(say "hi")") == R"("say \"hi\"")");
    CHECK(!tarProgram().empty());
    std::string output, error;
    CHECK(runAndWait(tarProgram(), {"--version"}, {}, &output, &error) == 0);
    CHECK(!output.empty());
    CHECK(runAndWait(fs::path("/definitely/not/here"), {}, {}, &output, &error) == -1);
    CHECK(!error.empty());
}

int main() {
    for (const TestCase& t : tests()) {
        const int before = g_failed;
        std::printf("[ RUN  ] %s\n", t.name);
        t.run();
        std::printf(g_failed == before ? "[  OK  ] %s\n" : "[ FAIL ] %s\n", t.name);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
