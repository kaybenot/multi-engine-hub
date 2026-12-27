#include "HubApp.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "HubVersion.h"
#include "I18n.h"
#include "core/Paths.h"
#include "core/Shell.h"
#include "Theme.h"
#include "core/Version.h"

namespace hub {
namespace fs = std::filesystem;

namespace {

enum BrowsePurpose { kBrowseAddProject = 1, kBrowseAddEngine, kBrowseNewLocation, kBrowseCloneLocation, kBrowseEnginesDir, kBrowseProjectsLocation };

void copyTo(char* dst, size_t size, const std::string& src) {
    std::snprintf(dst, size, "%s", src.c_str());
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// the last lines of a log, for an error message
std::string logTail(const fs::path& log, size_t lines = 12) {
    std::string text;
    if (!readTextFile(log, text)) return {};
    size_t pos = text.size();
    for (size_t n = 0; n <= lines && pos > 0; ++n) {
        pos = text.rfind('\n', pos - 1);
        if (pos == std::string::npos) {
            pos = 0;
            break;
        }
    }
    return text.substr(pos == 0 ? 0 : pos + 1);
}

std::string folderNameFromUrl(std::string url) {
    while (!url.empty() && (url.back() == '/' || url.back() == '\\')) url.pop_back();
    const size_t slash = url.find_last_of("/\\:");
    std::string name = slash == std::string::npos ? url : url.substr(slash + 1);
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".git") == 0) name.resize(name.size() - 4);
    return name;
}

std::string safeFileName(const std::string& s) {
    std::string out;
    for (char c : s) out.push_back(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? c : '_');
    return out.empty() ? "project" : out;
}

bool isInside(const fs::path& child, const fs::path& parent) {
    std::error_code ec;
    const fs::path c = fs::weakly_canonical(child, ec);
    const fs::path p = fs::weakly_canonical(parent, ec);
    const fs::path rel = c.lexically_relative(p);
    return !rel.empty() && *rel.begin() != "..";
}

// A button that fills with the accent color: the main action of a page or dialog.
bool primaryButton(const char* label, const ImVec2& size = ImVec2(0, 0)) {
    ImGui::PushStyleColor(ImGuiCol_Button, accentColor(0.75f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accentColor(0.9f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, accentColor(1.0f));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(3);
    return pressed;
}

void hint(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void heading(const char* text) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.45f);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

std::string engineLabel(const EngineInstall& e) {
    std::string s = e.version.empty() ? std::string("?") : e.version;
    if (e.source == EngineInstall::Source::Local) s += std::string("  (") + tr("local") + ": " + pathToUtf8(e.root.filename()) + ")";
    return s;
}

void centerNextWindow() {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
}

}  // namespace

HubApp::~HubApp() {
    if (fetch_) fetch_->cancel = true;
    if (install_) install_->status.cancel = true;
    if (clone_) clone_->status.cancel = true;
    for (Worker& w : workers_)
        if (w.thread.joinable()) w.thread.join();
    saveSettings();
}

void HubApp::init(SDL_Window* window) {
    window_ = window;
    settingsFile_ = hubConfigDir() / "settings.json";
    const bool firstStart = !settings_.load(settingsFile_);
    // the first start: the editor's own list of recent projects comes along
    if (!settings_.editorProjectsImported) {
        const auto recent = readEditorRecentProjects(editorSettingsFile());
        for (auto it = recent.rbegin(); it != recent.rend(); ++it) settings_.addProject(*it);
        settings_.editorProjectsImported = true;
    }
    if (settings_.language.empty()) settings_.language = systemLanguage();
    setLanguage(settings_.language);
    copyTo(tokenEdit_, sizeof(tokenEdit_), settings_.githubToken);
    copyTo(repoEdit_, sizeof(repoEdit_), settings_.engineRepo);
    copyTo(enginesDirEdit_, sizeof(enginesDirEdit_), settings_.enginesDir);
    copyTo(projectsLocationEdit_, sizeof(projectsLocationEdit_), settings_.projectsLocation);
    copyTo(registryEdit_, sizeof(registryEdit_), settings_.packageRegistry);
    if (firstStart) saveSettings();
    refreshEngines();
    startProjectScan();
    startReleaseFetch();
}

bool HubApp::busy() const {
    return fetch_ || packageFetch_ || scan_ || install_ || clone_ || creating_ || ImGui::GetTime() - toastAt_ < 5.0;
}

void HubApp::onFocusGained() {
    refreshEngines();
    startProjectScan();
}

void HubApp::showPage(const std::string& name) {
    if (name == "engines") page_ = Page::Engines;
    else if (name == "packages") page_ = Page::Packages;
    else if (name == "settings") page_ = Page::Settings;
    else page_ = Page::Projects;
}

void HubApp::saveSettings() {
    if (!settingsFile_.empty()) settings_.save(settingsFile_);
}

fs::path HubApp::logsDir() const { return hubConfigDir() / "logs"; }

void HubApp::refreshEngines() {
    engines_ = allEngines(settings_.enginesFolder(), settings_.localEngines);
    enginesScannedAt_ = ImGui::GetTime();
}

// ============================================================================ background work

void HubApp::startReleaseFetch() {
    if (fetch_) return;
    auto f = std::make_shared<ReleaseFetch>();
    fetch_ = f;
    const std::string repo = settings_.engineRepo, token = settings_.githubToken;
    // ME_HUB_RELEASES_FILE: a saved GET /releases answer instead of GitHub (tests, screenshots, offline mirrors)
    const char* fixture = std::getenv("ME_HUB_RELEASES_FILE");
    const std::string fixtureFile = fixture ? fixture : "";
    spawn([f, repo, token, fixtureFile] {
        std::vector<EngineRelease> list;
        std::string error;
        if (fixtureFile.empty()) {
            fetchReleases(repo, token, list, &error, &f->cancel);
        } else {
            std::string text;
            if (!readTextFile(pathFromUtf8(fixtureFile), text)) error = "cannot read " + fixtureFile;
            else parseReleases(text, platformId(), list, &error);
        }
        std::lock_guard lock(f->mutex);
        f->releases = std::move(list);
        f->error = std::move(error);
        f->done = true;
    });
}

void HubApp::pollReleaseFetch() {
    if (!fetch_) return;
    std::lock_guard lock(fetch_->mutex);
    if (!fetch_->done) return;
    releasesError_ = fetch_->error;
    if (releasesError_.empty()) releases_ = std::move(fetch_->releases);
    releasesLoaded_ = true;
    releasesFetchedAt_ = ImGui::GetTime();
    fetch_.reset();
}

std::string HubApp::registryUrl() const {
    return settings_.packageRegistry.empty() ? std::string(kDefaultPackageRegistry) : settings_.packageRegistry;
}

void HubApp::startPackageFetch() {
    if (packageFetch_) return;
    auto f = std::make_shared<PackageFetch>();
    packageFetch_ = f;
    // ME_HUB_REGISTRY_FILE: a saved index.json instead of the registry (tests, screenshots)
    const char* fixture = std::getenv("ME_HUB_REGISTRY_FILE");
    const std::string fixtureFile = fixture ? fixture : "", url = registryUrl();
    spawn([f, url, fixtureFile] {
        std::vector<RegistryPackage> list;
        std::string error;
        if (fixtureFile.empty()) {
            fetchPackageIndex(url, list, &error);
        } else {
            std::string text;
            if (!readTextFile(pathFromUtf8(fixtureFile), text)) error = "cannot read " + fixtureFile;
            else parsePackageIndex(text, list, &error);
        }
        std::lock_guard lock(f->mutex);
        f->packages = std::move(list);
        f->error = std::move(error);
        f->done = true;
    });
}

void HubApp::pollPackageFetch() {
    if (!packageFetch_) return;
    std::lock_guard lock(packageFetch_->mutex);
    if (!packageFetch_->done) return;
    packagesError_ = packageFetch_->error;
    if (packagesError_.empty()) packages_ = std::move(packageFetch_->packages);
    packagesLoaded_ = true;
    packageFetch_.reset();
}

void HubApp::startProjectScan() {
    if (scan_) return;
    auto s = std::make_shared<ProjectScan>();
    scan_ = s;
    const std::vector<std::string> folders = settings_.projects;
    spawn([s, folders] {
        std::vector<ProjectInfo> out;
        for (const std::string& f : folders) out.push_back(readProject(f));
        std::lock_guard lock(s->mutex);
        s->result = std::move(out);
        s->done = true;
    });
}

void HubApp::pollProjectScan() {
    if (!scan_) {
        if (ImGui::GetTime() - scannedAt_ > 10.0) startProjectScan();
        return;
    }
    std::lock_guard lock(scan_->mutex);
    if (!scan_->done) return;
    projects_ = std::move(scan_->result);
    scannedAt_ = ImGui::GetTime();
    scan_.reset();
}

void HubApp::reapWorkers() {
    std::erase_if(workers_, [](Worker& w) {
        if (!*w.done) return false;
        w.thread.join();
        return true;
    });
}

void HubApp::startInstall(const EngineRelease& release, const std::string& openAfter) {
    if (install_) {
        toast(tr("Another engine is being installed: wait for it to finish."));
        return;
    }
    auto job = std::make_shared<Install>();
    job->release = release;
    job->openAfter = openAfter;
    install_ = job;
    const fs::path enginesDir = settings_.enginesFolder();
    spawn([job, enginesDir] {
        job->status.set(tr("Reading the release manifest"));
        ReleaseManifest manifest;
        std::string error;
        bool ok = fetchManifest(job->release, manifest, &error);
        if (ok) ok = installRelease(job->release, manifest, enginesDir, hubCacheDir(), job->status, &error);
        job->ok = ok;
        job->error = error;
        job->finished = true;
    });
    page_ = page_ == Page::Settings ? Page::Engines : page_;
}

void HubApp::pollInstall() {
    if (!install_ || !install_->finished) return;
    auto job = install_;
    install_.reset();
    refreshEngines();
    if (!job->ok) {
        if (job->error != "cancelled") showMessage(tr("Installation failed"), trf("Multi Engine {} was not installed: {}", job->release.version, job->error));
        return;
    }
    toast(trf("Multi Engine {} installed", job->release.version));
    if (!job->openAfter.empty()) {
        for (const ProjectInfo& p : projects_)
            if (p.folder == job->openAfter) openProject(p);
    }
}

void HubApp::startClone(const std::string& url, const std::string& folder, const std::string& engineVersion) {
    auto job = std::make_shared<Clone>();
    job->url = url;
    job->folder = folder;
    job->engineVersion = engineVersion;
    clone_ = job;
    spawn([job] {
        const fs::path git = findProgram("git");
        if (git.empty()) {
            job->error = tr("git was not found: install Git (https://git-scm.com) and try again.");
            job->finished = true;
            return;
        }
        job->status.set(trf("Cloning {}", job->url));
        std::string output, error;
        const std::vector<std::string> args = job->engineVersion.empty() ? std::vector<std::string>{"clone", "--", job->url, job->folder}
                                                                         : engineSourceCloneArgs(job->url, job->engineVersion, job->folder);
        const int code = runAndWait(git, args, {}, &output, &error);
        if (code != 0) {
            job->error = !error.empty() ? error : output;
        } else if (!job->engineVersion.empty()) {
            if (detectEngine(pathFromUtf8(job->folder))) job->ok = true;
            else job->error = tr("The repository was cloned, but it is not a Multi Engine source folder.");
        } else if (findProjectFile(pathFromUtf8(job->folder)).empty()) {
            job->error = tr("The repository was cloned, but it has no .meproject file at its top: it is not a Multi Engine project.");
        } else {
            job->ok = true;
        }
        job->finished = true;
    });
}

void HubApp::pollClone() {
    if (!clone_ || !clone_->finished) return;
    auto job = clone_;
    clone_.reset();
    if (!job->ok) {
        showMessage(tr("Clone failed"), job->error);
        return;
    }
    if (!job->engineVersion.empty()) {
        settings_.addLocalEngine(job->folder);
        saveSettings();
        refreshEngines();
        toast(trf("The source of Multi Engine {} is in {}: build it (build.bat) to use its editor.", job->engineVersion, job->folder));
        return;
    }
    settings_.addProject(job->folder);
    saveSettings();
    startProjectScan();
    toast(trf("Cloned into {}", job->folder));
}

void HubApp::pollCreating() {
    if (!creating_) return;
    Creating& c = *creating_;
    const bool created = !findProjectFile(c.folder).empty();
    const bool running = c.process->running();
    if (created) {
        const std::string folder = normalizeFolder(pathToUtf8(c.folder));
        settings_.addProject(folder);
        if (c.local) settings_.projectEngines[folder] = c.engineRoot;
        saveSettings();
        startProjectScan();
        toast(trf("Project created: {}", folder));
        if (running) launched_.push_back({std::move(c.process), folder, c.engineRoot});
        creating_.reset();
        return;
    }
    if (!running) {
        const std::string tail = logTail(c.log);
        showMessage(tr("The project was not created"),
                    trf("The editor ended with exit code {}.", std::to_string(c.process->exitCode())) + "\n\n" + tail);
        creating_.reset();
        return;
    }
    if (ImGui::GetTime() - c.startedAt > 90.0) {
        showMessage(tr("The project was not created"),
                    tr("The editor started but made no project. Engines older than 0.4.0 cannot create projects from the hub: open the editor and use its own New Project."));
        launched_.push_back({std::move(c.process), std::string(), c.engineRoot});
        creating_.reset();
    }
}

void HubApp::pollLaunched() {
    std::erase_if(launched_, [](Launched& l) { return !l.process->running(); });
}

void HubApp::browseFolder(int purpose) {
    struct Request {
        std::shared_ptr<BrowseResult> result;
        int purpose;
    };
    auto* request = new Request{browse_, purpose};
    std::string start;
    switch (purpose) {
        case kBrowseNewLocation: start = newLocation_; break;
        case kBrowseCloneLocation: start = cloneLocation_; break;
        case kBrowseEnginesDir: start = pathToUtf8(settings_.enginesFolder()); break;
        default: start = settings_.projectsLocation; break;
    }
    SDL_ShowOpenFolderDialog(
        [](void* user, const char* const* files, int) {
            std::unique_ptr<Request> req(static_cast<Request*>(user));
            if (!files || !files[0]) return;  // cancelled or failed
            std::lock_guard lock(req->result->mutex);
            req->result->purpose = req->purpose;
            req->result->folder = files[0];
            req->result->ready = true;
        },
        request, window_, start.empty() ? nullptr : start.c_str(), false);
}

void HubApp::pollBrowse() {
    std::string folder;
    int purpose = 0;
    {
        std::lock_guard lock(browse_->mutex);
        if (!browse_->ready) return;
        browse_->ready = false;
        folder = browse_->folder;
        purpose = browse_->purpose;
    }
    switch (purpose) {
        case kBrowseAddProject: addExistingProject(folder); break;
        case kBrowseAddEngine: addLocalEngine(folder); break;
        case kBrowseNewLocation: copyTo(newLocation_, sizeof(newLocation_), folder); break;
        case kBrowseCloneLocation: copyTo(cloneLocation_, sizeof(cloneLocation_), folder); break;
        case kBrowseEnginesDir: copyTo(enginesDirEdit_, sizeof(enginesDirEdit_), folder); break;
        case kBrowseProjectsLocation: copyTo(projectsLocationEdit_, sizeof(projectsLocationEdit_), folder); break;
        default: break;
    }
}

void HubApp::addExistingProject(const std::string& folder) {
    if (findProjectFile(pathFromUtf8(folder)).empty()) {
        showMessage(tr("Not a project"), trf("{} has no .meproject file: it is not a Multi Engine project.", folder));
        return;
    }
    settings_.addProject(folder);
    saveSettings();
    startProjectScan();
}

void HubApp::addLocalEngine(const std::string& folder) {
    auto e = detectEngine(pathFromUtf8(folder));
    if (!e) {
        showMessage(tr("Not an engine"), trf("{} is not a Multi Engine folder (no core/include/me/core/EngineVersion.h and no editor).", folder));
        return;
    }
    settings_.addLocalEngine(folder);
    saveSettings();
    refreshEngines();
    if (!e->hasEditor()) toast(tr("Added. Its editor is not built yet: build the engine (build.bat) to use it."));
}

void HubApp::showMessage(const std::string& title, const std::string& text) {
    messageTitle_ = title;
    messageText_ = text;
    openMessage_ = true;
}

void HubApp::toast(const std::string& text) {
    toast_ = text;
    toastAt_ = ImGui::GetTime();
}

const EngineInstall* HubApp::engineForProject(const ProjectInfo& project) const {
    if (auto it = settings_.projectEngines.find(project.folder); it != settings_.projectEngines.end()) {
        for (const EngineInstall& e : engines_)
            if (e.hasEditor() && normalizeFolder(pathToUtf8(e.root)) == normalizeFolder(it->second)) return &e;
    }
    if (project.engineVersion.empty()) return newestEngine(engines_);
    return findEngine(engines_, project.engineVersion);
}

const EngineRelease* HubApp::releaseFor(const std::string& version) const {
    const auto want = Version::parse(version);
    for (const EngineRelease& r : releases_) {
        const auto have = Version::parse(r.version);
        if (want && have && *want == *have) return &r;
    }
    return nullptr;
}

// ============================================================================ opening projects

void HubApp::openProject(const ProjectInfo& project, const EngineInstall* chosen, bool confirmed) {
    if (!project.exists) {
        showMessage(tr("Project not found"), trf("There is no Multi Engine project in {} any more.", project.folder));
        return;
    }
    const EngineInstall* engine = chosen ? chosen : engineForProject(project);
    if (!engine) {
        pending_ = project;
        openMissing_ = true;
        return;
    }
    const auto have = Version::parse(engine->version), want = Version::parse(project.engineVersion);
    if (!confirmed && have && want && *have != *want) {
        pending_ = project;
        pendingEngineRoot_ = pathToUtf8(engine->root);
        openUpgrade_ = true;
        return;
    }
    if (chosen) settings_.projectEngines[project.folder] = normalizeFolder(pathToUtf8(engine->root));
    launchEditor(*engine, project.folder);
}

void HubApp::launchEditor(const EngineInstall& engine, const std::string& projectFolder) {
    std::string error;
    const fs::path log = logsDir() / ("editor-" + safeFileName(pathToUtf8(pathFromUtf8(projectFolder).filename())) + ".log");
    auto process = Process::start(engine.editor, openProjectArgs(pathFromUtf8(projectFolder)), engine.editor.parent_path(), log, &error);
    if (!process) {
        showMessage(tr("The editor did not start"), error);
        return;
    }
    launched_.push_back({std::move(process), projectFolder, pathToUtf8(engine.root)});
    settings_.addProject(projectFolder);
    saveSettings();
    startProjectScan();
    toast(trf("Opening {} with Multi Engine {}", pathToUtf8(pathFromUtf8(projectFolder).filename()), engine.version));
}

// ============================================================================ frame

void HubApp::draw() {
    pollReleaseFetch();
    pollPackageFetch();
    pollProjectScan();
    pollInstall();
    pollClone();
    pollCreating();
    pollLaunched();
    pollBrowse();
    reapWorkers();
    if (ImGui::GetTime() - enginesScannedAt_ > 15.0) refreshEngines();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##hub", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(2);
    const float sidebar = 210.0f * ImGui::GetStyle().FontSizeBase / 16.0f;
    drawSidebar(sidebar);
    ImGui::SameLine(0, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 18));
    ImGui::BeginChild("##page", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    switch (page_) {
        case Page::Projects: drawProjects(); break;
        case Page::Engines: drawEngines(); break;
        case Page::Packages: drawPackages(); break;
        case Page::Settings: drawSettings(); break;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    drawNewProjectDialog();
    drawCloneDialog();
    drawSourceDialog();
    drawDeleteDialog();
    drawMissingEngineDialog();
    drawUpgradeDialog();
    drawMessageDialog();
    drawToast();
    ImGui::End();
}

void HubApp::drawSidebar(float width) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 18));
    ImGui::BeginChild("##sidebar", ImVec2(width, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.35f);
    ImGui::TextUnformatted("Multi Engine");
    ImGui::PopFont();
    ImGui::TextDisabled("Hub %s", kHubVersion);
    ImGui::Dummy(ImVec2(0, 14));

    struct Item {
        Page page;
        const char* label;
    };
    const Item items[] = {{Page::Projects, tr("Projects")}, {Page::Engines, tr("Engines")}, {Page::Packages, tr("Packages")}, {Page::Settings, tr("Settings")}};
    const float h = ImGui::GetFrameHeight() * 1.35f;
    for (const Item& it : items) {
        const bool selected = page_ == it.page;
        if (selected) ImGui::PushStyleColor(ImGuiCol_Header, accentColor(0.35f));
        if (ImGui::Selectable(it.label, selected, ImGuiSelectableFlags_None, ImVec2(0, h))) page_ = it.page;
        if (selected) ImGui::PopStyleColor();
    }

    // what is going on, at the bottom
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - lineH * 4.5f);
    ImGui::Separator();
    if (install_) {
        ImGui::TextDisabled("%s", trf("Installing {}", install_->release.version).c_str());
        const float f = install_->status.fraction();
        ImGui::ProgressBar(f < 0 ? -1.0f * static_cast<float>(ImGui::GetTime()) : f, ImVec2(-1, 0), "");
    } else {
        int installed = 0;
        for (const EngineInstall& e : engines_)
            if (e.hasEditor()) ++installed;
        ImGui::TextDisabled("%s", trf("{} engines, {} projects", std::to_string(installed), std::to_string(settings_.projects.size())).c_str());
        if (!launched_.empty()) ImGui::TextDisabled("%s", trf("{} editors running", std::to_string(launched_.size())).c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ============================================================================ Projects

void HubApp::drawProjects() {
    heading(tr("Projects"));
    ImGui::SameLine();
    const float right = ImGui::GetContentRegionMax().x;
    const float searchW = 220.0f * ImGui::GetStyle().FontSizeBase / 16.0f;
    ImGui::SetCursorPosX(right - searchW);
    ImGui::SetNextItemWidth(searchW);
    ImGui::InputTextWithHint("##filter", tr("Search"), filter_, sizeof(filter_));
    ImGui::Spacing();

    if (primaryButton(tr("New project..."))) {
        newName_[0] = 0;
        std::string location = settings_.projectsLocation;
        if (location.empty() && !settings_.projects.empty()) location = pathToUtf8(pathFromUtf8(settings_.projects.front()).parent_path());
        copyTo(newLocation_, sizeof(newLocation_), location);
        newEngine_ = 0;
        newError_.clear();
        openNewProject_ = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Add existing..."))) browseFolder(kBrowseAddProject);
    ImGui::SameLine();
    ImGui::BeginDisabled(clone_ != nullptr);
    if (ImGui::Button(tr("Clone from git..."))) {
        cloneUrl_[0] = 0;
        copyTo(cloneLocation_, sizeof(cloneLocation_), settings_.projectsLocation);
        openClone_ = true;
    }
    ImGui::EndDisabled();
    if (clone_) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", clone_->status.stage().c_str());
    }
    if (creating_) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", trf("Creating {}...", pathToUtf8(creating_->folder.filename())).c_str());
    }
    ImGui::Spacing();

    if (projects_.empty()) {
        ImGui::Dummy(ImVec2(0, 20));
        hint(scan_ ? tr("Reading projects...") : tr("No projects yet: create one, add an existing folder or clone a repository."));
        return;
    }

    const std::string filter = lower(filter_);
    std::string removeFolder;
    if (ImGui::BeginTable("projects", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_Resizable,
                          ImVec2(0, 0))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(tr("Project"), ImGuiTableColumnFlags_WidthStretch, 0.3f);
        ImGui::TableSetupColumn(tr("Engine"), ImGuiTableColumnFlags_WidthStretch, 0.16f);
        ImGui::TableSetupColumn(tr("Folder"), ImGuiTableColumnFlags_WidthStretch, 0.34f);
        ImGui::TableSetupColumn(tr("Modified"), ImGuiTableColumnFlags_WidthStretch, 0.14f);
        ImGui::TableSetupColumn("git", ImGuiTableColumnFlags_WidthFixed, 34.0f);
        ImGui::TableHeadersRow();
        for (const ProjectInfo& p : projects_) {
            if (!filter.empty() && lower(p.name + " " + p.folder).find(filter) == std::string::npos) continue;
            ImGui::PushID(p.folder.c_str());
            ImGui::TableNextRow(ImGuiTableRowFlags_None, ImGui::GetTextLineHeight() * 2.4f);
            ImGui::TableNextColumn();
            const EngineInstall* engine = p.exists ? engineForProject(p) : nullptr;
            const bool running = std::any_of(launched_.begin(), launched_.end(), [&](const Launched& l) { return l.project == p.folder; });
            if (!p.exists) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::Selectable(p.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                                  ImVec2(0, ImGui::GetTextLineHeight() * 2.2f)))
                openProject(p);
            if (!p.exists) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered() && p.exists)
                ImGui::SetItemTooltip("%s", engine ? trf("Open with Multi Engine {}", engine->version).c_str() : tr("Open (the engine is not installed)"));
            if (ImGui::BeginPopupContextItem("ctx")) {
                if (ImGui::MenuItem(tr("Open"), nullptr, false, p.exists)) openProject(p);
                if (ImGui::BeginMenu(tr("Open with"), p.exists)) {
                    for (const EngineInstall& e : engines_)
                        if (e.hasEditor() && ImGui::MenuItem(engineLabel(e).c_str(), nullptr, engine == &e)) openProject(p, &e);
                    if (settings_.projectEngines.count(p.folder)) {
                        ImGui::Separator();
                        if (ImGui::MenuItem(tr("Use the project's own version again"))) {
                            settings_.projectEngines.erase(p.folder);
                            saveSettings();
                        }
                    }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem(tr("Show in file manager"), nullptr, false, p.exists)) revealInFileManager(pathFromUtf8(p.folder));
                ImGui::Separator();
                if (ImGui::MenuItem(tr("Remove from list"))) removeFolder = p.folder;
                if (ImGui::MenuItem(tr("Delete project with files..."), nullptr, false, p.exists && !running)) {
                    deleteFolder_ = p.folder;
                    deleteName_ = p.name;
                    deleteConfirm_[0] = 0;
                    deletePermanently_ = false;
                    openDelete_ = true;
                }
                ImGui::EndPopup();
            }
            if (running) {
                ImGui::SameLine();
                ImGui::TextColored(goodColor(), "%s", tr("running"));
            }

            ImGui::TableNextColumn();
            if (!p.exists) {
                ImGui::TextColored(badColor(), "%s", tr("missing"));
                ImGui::SameLine();
                if (ImGui::SmallButton(tr("Remove"))) removeFolder = p.folder;
            } else if (engine) {
                const bool sameVersion = p.engineVersion.empty() || Version::parse(engine->version) == Version::parse(p.engineVersion);
                ImGui::TextColored(sameVersion ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : warnColor(), "%s", engine->version.c_str());
                if (!sameVersion) ImGui::SetItemTooltip("%s", trf("Saved with {}; opens with {} (upgrade)", p.engineVersion, engine->version).c_str());
                else if (engine->source == EngineInstall::Source::Local) ImGui::SetItemTooltip("%s", pathToUtf8(engine->root).c_str());
            } else {
                ImGui::TextColored(warnColor(), "%s", p.engineVersion.c_str());
                ImGui::SetItemTooltip("%s", tr("This engine version is not installed"));
                if (const EngineRelease* r = releaseFor(p.engineVersion); r && r->archive) {
                    ImGui::SameLine();
                    ImGui::BeginDisabled(install_ != nullptr);
                    if (ImGui::SmallButton(tr("Install"))) startInstall(*r);
                    ImGui::EndDisabled();
                }
            }
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", p.folder.c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", formatTime(p.modified).c_str());
            ImGui::TableNextColumn();
            if (p.git) ImGui::TextColored(goodColor(), "git");
            else ImGui::TextDisabled("-");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (!removeFolder.empty()) {
        settings_.removeProject(removeFolder);
        std::erase_if(projects_, [&](const ProjectInfo& p) { return p.folder == removeFolder; });
        saveSettings();
    }
}

void HubApp::drawNewProjectDialog() {
    const char* id = "###newProject";
    if (openNewProject_) {
        ImGui::OpenPopup(id);
        openNewProject_ = false;
    }
    centerNextWindow();
    ImGui::SetNextWindowSize(ImVec2(560 * ImGui::GetStyle().FontSizeBase / 16.0f, 0));
    if (!ImGui::BeginPopupModal((std::string(tr("New project")) + id).c_str(), nullptr, ImGuiWindowFlags_NoResize)) return;
    std::vector<const EngineInstall*> usable;
    for (const EngineInstall& e : engines_)
        if (e.hasEditor() && Version::parse(e.version)) usable.push_back(&e);
    if (usable.empty()) {
        hint(tr("No engine is installed yet. Install one on the Engines page first."));
        if (primaryButton(tr("Go to Engines"))) {
            page_ = Page::Engines;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    newEngine_ = std::clamp(newEngine_, 0, static_cast<int>(usable.size()) - 1);
    const float labelW = 130.0f * ImGui::GetStyle().FontSizeBase / 16.0f;
    auto label = [&](const char* text) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        ImGui::SameLine(labelW);
        ImGui::SetNextItemWidth(-1);
    };
    label(tr("Name"));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputText("##name", newName_, sizeof(newName_));
    label(tr("Location"));
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize(tr("Browse...")).x - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputText("##location", newLocation_, sizeof(newLocation_));
    ImGui::SameLine();
    if (ImGui::Button(tr("Browse..."))) browseFolder(kBrowseNewLocation);
    label(tr("Engine"));
    if (ImGui::BeginCombo("##engine", engineLabel(*usable[static_cast<size_t>(newEngine_)]).c_str())) {
        for (size_t i = 0; i < usable.size(); ++i)
            if (ImGui::Selectable(engineLabel(*usable[i]).c_str(), static_cast<int>(i) == newEngine_)) newEngine_ = static_cast<int>(i);
        ImGui::EndCombo();
    }
    label(tr("Game type"));
    const char* types[] = {tr("Multiplayer (dedicated server)"), tr("Singleplayer"), tr("Both (singleplayer and online)")};
    ImGui::Combo("##type", &newGameType_, types, 3);
    // the settings to start with: what this engine offers
    const fs::path& presetRoot = usable[static_cast<size_t>(newEngine_)]->root;
    if (const std::string of = pathToUtf8(presetRoot) + "|" + language(); ImGui::IsWindowAppearing() || newPresetsOf_ != of) {
        newPresets_ = projectPresets(presetRoot, language());
        newPresetsOf_ = of;
    }
    const auto preset = std::find_if(newPresets_.begin(), newPresets_.end(), [&](const ProjectPreset& p) { return p.id == newPreset_; });
    if (preset == newPresets_.end()) newPreset_ = newPresets_.empty() ? std::string() : newPresets_.front().id;
    if (!newPresets_.empty()) {
        const ProjectPreset& chosen = preset == newPresets_.end() ? newPresets_.front() : *preset;
        label(tr("Starting settings"));
        if (ImGui::BeginCombo("##preset", chosen.name.c_str())) {
            for (const ProjectPreset& p : newPresets_) {
                if (ImGui::Selectable(p.name.c_str(), p.id == newPreset_)) newPreset_ = p.id;
                if (ImGui::IsItemHovered() && !p.what.empty()) ImGui::SetTooltip("%s", p.what.c_str());
            }
            ImGui::EndCombo();
        }
        ImGui::SetCursorPosX(labelW);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", (chosen.what + " " + tr("Everything can be changed later.")).c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::SetCursorPosX(labelW);
    ImGui::Checkbox(tr("Create a git repository"), &newGit_);
    if (newName_[0] && newLocation_[0]) {
        ImGui::SetCursorPosX(labelW);
        ImGui::TextDisabled("%s", pathToUtf8(pathFromUtf8(newLocation_) / pathFromUtf8(newName_)).c_str());
    }
    if (!newError_.empty()) ImGui::TextColored(badColor(), "%s", newError_.c_str());
    ImGui::Spacing();
    ImGui::BeginDisabled(creating_.has_value());
    if (primaryButton(tr("Create"), ImVec2(120, 0))) {
        const std::string name = newName_;
        const fs::path parent = pathFromUtf8(newLocation_);
        const fs::path folder = parent / pathFromUtf8(name);
        std::error_code ec;
        if (!validProjectName(name)) newError_ = tr("Enter a name that can be a folder name (no / \\ : * ? \" < > |).");
        else if (std::string(newLocation_).empty()) newError_ = tr("Choose where the project goes.");
        else if (fs::exists(folder, ec) && !fs::is_empty(folder, ec)) newError_ = tr("That folder exists and is not empty.");
        else {
            const EngineInstall& engine = *usable[static_cast<size_t>(newEngine_)];
            fs::create_directories(parent, ec);
            const fs::path log = logsDir() / ("create-" + safeFileName(name) + ".log");
            std::string error;
            auto process = Process::start(engine.editor, createProjectArgs(parent, name, static_cast<GameType>(newGameType_), newGit_, newPreset_), engine.editor.parent_path(), log, &error);
            if (!process) {
                newError_ = error;
            } else {
                creating_ = Creating{std::move(process), folder, log, normalizeFolder(pathToUtf8(engine.root)), engine.source == EngineInstall::Source::Local, ImGui::GetTime()};
                if (settings_.projectsLocation.empty()) {
                    settings_.projectsLocation = newLocation_;
                    copyTo(projectsLocationEdit_, sizeof(projectsLocationEdit_), settings_.projectsLocation);
                    saveSettings();
                }
                ImGui::CloseCurrentPopup();
            }
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel"), ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void HubApp::drawCloneDialog() {
    const char* id = "###clone";
    if (openClone_) {
        ImGui::OpenPopup(id);
        openClone_ = false;
    }
    centerNextWindow();
    ImGui::SetNextWindowSize(ImVec2(560 * ImGui::GetStyle().FontSizeBase / 16.0f, 0));
    if (!ImGui::BeginPopupModal((std::string(tr("Clone a project from git")) + id).c_str(), nullptr, ImGuiWindowFlags_NoResize)) return;
    ImGui::TextUnformatted(tr("Repository URL"));
    ImGui::SetNextItemWidth(-1);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextWithHint("##url", "https://github.com/me/my-game.git", cloneUrl_, sizeof(cloneUrl_));
    ImGui::TextUnformatted(tr("Into the folder"));
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize(tr("Browse...")).x - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputText("##location", cloneLocation_, sizeof(cloneLocation_));
    ImGui::SameLine();
    if (ImGui::Button(tr("Browse..."))) browseFolder(kBrowseCloneLocation);
    const std::string name = folderNameFromUrl(cloneUrl_);
    const bool valid = !name.empty() && cloneLocation_[0] != 0;
    if (valid) ImGui::TextDisabled("%s", pathToUtf8(pathFromUtf8(cloneLocation_) / pathFromUtf8(name)).c_str());
    hint(tr("Signing in to GitHub is handled by git itself (Git Credential Manager)."));
    ImGui::Spacing();
    ImGui::BeginDisabled(!valid);
    if (primaryButton(tr("Clone"), ImVec2(120, 0))) {
        startClone(cloneUrl_, pathToUtf8(pathFromUtf8(cloneLocation_) / pathFromUtf8(name)));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel"), ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void HubApp::drawSourceDialog() {
    const char* id = "###source";
    if (openSource_) {
        ImGui::OpenPopup(id);
        openSource_ = false;
    }
    centerNextWindow();
    ImGui::SetNextWindowSize(ImVec2(560 * ImGui::GetStyle().FontSizeBase / 16.0f, 0));
    if (!ImGui::BeginPopupModal((trf("Get the source of Multi Engine {}", sourceVersion_) + id).c_str(), nullptr, ImGuiWindowFlags_NoResize)) return;
    const std::string url = engineSourceUrl(settings_.engineRepo);
    ImGui::TextWrapped("%s", trf("A git clone of {} at the tag v{}, with the whole history.", url, sourceVersion_).c_str());
    ImGui::Spacing();
    ImGui::TextUnformatted(tr("Into the folder"));
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize(tr("Browse...")).x - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputText("##location", cloneLocation_, sizeof(cloneLocation_));
    ImGui::SameLine();
    if (ImGui::Button(tr("Browse..."))) browseFolder(kBrowseCloneLocation);
    const bool valid = cloneLocation_[0] != 0;
    const std::string folder = valid ? pathToUtf8(pathFromUtf8(cloneLocation_) / pathFromUtf8(engineSourceFolderName(sourceVersion_))) : std::string();
    if (valid) ImGui::TextDisabled("%s", folder.c_str());
    hint(tr("It is added as a local engine. Build it (build.bat) to use its editor, and create a branch for your change."));
    ImGui::Spacing();
    ImGui::BeginDisabled(!valid);
    if (primaryButton(tr("Clone"), ImVec2(120, 0))) {
        startClone(url, folder, sourceVersion_);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel"), ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void HubApp::drawDeleteDialog() {
    const char* id = "###delete";
    if (openDelete_) {
        ImGui::OpenPopup(id);
        openDelete_ = false;
    }
    centerNextWindow();
    if (!ImGui::BeginPopupModal((std::string(tr("Delete project")) + id).c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const fs::path folder = pathFromUtf8(deleteFolder_);
    ImGui::TextUnformatted(trf("Delete the project \"{}\" with all its files?", deleteName_).c_str());
    ImGui::TextDisabled("%s", deleteFolder_.c_str());
    if (trashAvailable()) ImGui::Checkbox(tr("Delete permanently (skip the recycle bin)"), &deletePermanently_);
    if (!trashAvailable() || deletePermanently_) ImGui::TextColored(badColor(), "%s", tr("The whole folder will be deleted for good."));
    else ImGui::TextDisabled("%s", tr("The whole folder goes to the recycle bin."));
    // never an engine (a project inside an engine folder is fine, the other way round not)
    bool holdsEngine = isInside(settings_.enginesFolder(), folder);
    for (const EngineInstall& e : engines_) holdsEngine = holdsEngine || isInside(e.root, folder);
    if (holdsEngine) ImGui::TextColored(badColor(), "%s", tr("An engine is inside this folder: it cannot be deleted from here."));
    ImGui::Spacing();
    ImGui::TextUnformatted(tr("Type the project name to confirm:"));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(320);
    const bool enter = ImGui::InputText("##confirm", deleteConfirm_, sizeof(deleteConfirm_), ImGuiInputTextFlags_EnterReturnsTrue);
    const bool valid = !holdsEngine && !deleteName_.empty() && deleteName_ == deleteConfirm_;
    ImGui::BeginDisabled(!valid);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.20f, 0.20f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.75f, 0.25f, 0.25f, 1.0f));
    if (ImGui::Button(tr("Delete"), ImVec2(120, 0)) || (enter && valid)) {
        std::string error;
        if (findProjectFile(folder).empty()) showMessage(tr("Not deleted"), trf("{} is not a Multi Engine project (no .meproject).", deleteFolder_));
        else if (deletePermanently_ ? deletePermanently(folder, &error) : moveToTrash(folder, &error)) {
            settings_.removeProject(deleteFolder_);
            saveSettings();
            startProjectScan();
            toast(trf("Project deleted: {}", deleteFolder_));
        } else {
            showMessage(tr("Not deleted"), error);
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopStyleColor(2);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel"), ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void HubApp::drawMissingEngineDialog() {
    const char* id = "###missing";
    if (openMissing_) {
        ImGui::OpenPopup(id);
        openMissing_ = false;
    }
    centerNextWindow();
    ImGui::SetNextWindowSize(ImVec2(520 * ImGui::GetStyle().FontSizeBase / 16.0f, 0));
    if (!ImGui::BeginPopupModal((std::string(tr("Engine not installed")) + id).c_str(), nullptr, ImGuiWindowFlags_NoResize)) return;
    ImGui::TextWrapped("%s", trf("\"{}\" was saved with Multi Engine {}, which is not installed.", pending_.name, pending_.engineVersion).c_str());
    ImGui::Spacing();
    const EngineRelease* release = releaseFor(pending_.engineVersion);
    if (release && release->archive) {
        if (primaryButton(trf("Install {} and open", pending_.engineVersion).c_str())) {
            startInstall(*release, pending_.folder);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", formatSize(release->archive->size).c_str());
    } else if (fetch_) {
        ImGui::TextDisabled("%s", tr("Checking the releases on GitHub..."));
    } else {
        hint(release ? trf("Version {} has no build for this platform.", pending_.engineVersion).c_str()
                     : trf("Version {} is not among the releases on GitHub (a development build?). Add its engine folder on the Engines page.", pending_.engineVersion).c_str());
    }
    if (const EngineInstall* newest = newestEngine(engines_)) {
        if (ImGui::Button(trf("Open with {}", newest->version).c_str())) {
            ImGui::CloseCurrentPopup();
            openProject(pending_, newest);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void HubApp::drawUpgradeDialog() {
    const char* id = "###upgrade";
    if (openUpgrade_) {
        ImGui::OpenPopup(id);
        openUpgrade_ = false;
    }
    centerNextWindow();
    ImGui::SetNextWindowSize(ImVec2(540 * ImGui::GetStyle().FontSizeBase / 16.0f, 0));
    if (!ImGui::BeginPopupModal((std::string(tr("Different engine version")) + id).c_str(), nullptr, ImGuiWindowFlags_NoResize)) return;
    const EngineInstall* engine = nullptr;
    for (const EngineInstall& e : engines_)
        if (pathToUtf8(e.root) == pendingEngineRoot_ && e.hasEditor()) engine = &e;
    if (!engine) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const bool upgrade = versionLess(pending_.engineVersion, engine->version);
    if (upgrade)
        ImGui::TextWrapped("%s", trf("\"{}\" was saved with Multi Engine {}. Opening it with {} upgrades it: older engines may not open it afterwards. Commit or back up the project first.",
                                     pending_.name, pending_.engineVersion, engine->version).c_str());
    else
        ImGui::TextWrapped("%s", trf("\"{}\" was saved with a newer Multi Engine ({}). Engine {} may not read everything in it.", pending_.name, pending_.engineVersion, engine->version).c_str());
    ImGui::Spacing();
    if (primaryButton(trf("Open with {}", engine->version).c_str())) {
        ImGui::CloseCurrentPopup();
        openProject(pending_, engine, true);
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void HubApp::drawMessageDialog() {
    const char* id = "###message";
    if (openMessage_) {
        ImGui::OpenPopup(id);
        openMessage_ = false;
    }
    centerNextWindow();
    ImGui::SetNextWindowSize(ImVec2(560 * ImGui::GetStyle().FontSizeBase / 16.0f, 0));
    if (!ImGui::BeginPopupModal((messageTitle_ + id).c_str(), nullptr, ImGuiWindowFlags_NoResize)) return;
    ImGui::TextWrapped("%s", messageText_.c_str());
    ImGui::Spacing();
    if (primaryButton(tr("OK"), ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_Enter)) ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    if (ImGui::Button(tr("Copy"))) ImGui::SetClipboardText(messageText_.c_str());
    ImGui::EndPopup();
}

void HubApp::drawToast() {
    const double age = ImGui::GetTime() - toastAt_;
    if (toast_.empty() || age > 5.0) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - 20, vp->WorkPos.y + vp->WorkSize.y - 20), ImGuiCond_Always, ImVec2(1, 1));
    ImGui::SetNextWindowBgAlpha(static_cast<float>(std::min(1.0, (5.0 - age) * 2.0)) * 0.95f);
    ImGui::Begin("##toast", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::TextUnformatted(toast_.c_str());
    ImGui::End();
}

// ============================================================================ Engines

void HubApp::drawEngines() {
    heading(tr("Engines"));
    ImGui::Spacing();
    if (ImGui::Button(tr("Add local engine folder..."))) browseFolder(kBrowseAddEngine);
    ImGui::SetItemTooltip("%s", tr("An unpacked engine or a source checkout with a build (build.bat), e.g. to work on the engine itself."));
    ImGui::SameLine();
    if (ImGui::Button(tr("Open engines folder"))) {
        std::error_code ec;
        fs::create_directories(settings_.enginesFolder(), ec);
        revealInFileManager(settings_.enginesFolder());
    }
    ImGui::Spacing();

    // ---- installed
    ImGui::SeparatorText(tr("Installed"));
    const EngineInstall* removeEngine = nullptr;
    std::string removeLocal;
    if (engines_.empty()) hint(tr("No engines yet: install one below."));
    else if (ImGui::BeginTable("installed", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX)) {
        ImGui::TableSetupColumn(tr("Version"), ImGuiTableColumnFlags_WidthStretch, 0.11f);
        ImGui::TableSetupColumn(tr("Source"), ImGuiTableColumnFlags_WidthStretch, 0.14f);
        ImGui::TableSetupColumn(tr("Folder"), ImGuiTableColumnFlags_WidthStretch, 0.43f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, 0.32f);
        ImGui::TableHeadersRow();
        for (const EngineInstall& e : engines_) {
            ImGui::PushID(pathToUtf8(e.root).c_str());
            ImGui::TableNextRow(ImGuiTableRowFlags_None, ImGui::GetFrameHeight() * 1.3f);
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(e.version.empty() ? "?" : e.version.c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (e.source == EngineInstall::Source::Release) ImGui::TextUnformatted(tr("Release"));
            else if (e.version.empty() && !e.hasEditor()) ImGui::TextColored(badColor(), "%s", tr("missing"));
            else if (!e.hasEditor()) ImGui::TextColored(warnColor(), "%s", tr("Local, not built"));
            else ImGui::TextUnformatted(tr("Local folder"));
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", pathToUtf8(e.root).c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton(tr("Show"))) revealInFileManager(e.root);
            ImGui::SameLine();
            if (e.source == EngineInstall::Source::Release && !e.version.empty()) {
                ImGui::BeginDisabled(clone_ != nullptr);
                if (ImGui::SmallButton(tr("Get source"))) {
                    sourceVersion_ = e.version;
                    copyTo(cloneLocation_, sizeof(cloneLocation_), settings_.projectsLocation);
                    openSource_ = true;
                }
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("%s", tr("Clone the engine's repository at this version's tag, to change the engine itself."));
                ImGui::SameLine();
            }
            if (e.source == EngineInstall::Source::Release) {
                const bool inUse = std::any_of(launched_.begin(), launched_.end(), [&](const Launched& l) { return l.engine == pathToUtf8(e.root); });
                ImGui::BeginDisabled(inUse);
                if (ImGui::SmallButton(tr("Uninstall"))) removeEngine = &e;
                ImGui::EndDisabled();
                if (inUse) ImGui::SetItemTooltip("%s", tr("Its editor is running"));
            } else if (ImGui::SmallButton(tr("Remove from list"))) {
                removeLocal = pathToUtf8(e.root);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removeEngine) {
        std::string error;
        const std::string version = removeEngine->version;
        if (uninstallEngine(*removeEngine, settings_.enginesFolder(), &error)) toast(trf("Multi Engine {} uninstalled", version));
        if (!error.empty()) showMessage(tr("Uninstall"), error);
        refreshEngines();
    }
    if (!removeLocal.empty()) {
        settings_.removeLocalEngine(removeLocal);
        saveSettings();
        refreshEngines();
    }

    if (clone_ && !clone_->engineVersion.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("%s", clone_->status.stage().c_str());
    }

    // ---- install in progress
    if (install_) {
        ImGui::Spacing();
        ImGui::TextUnformatted(trf("Installing Multi Engine {}", install_->release.version).c_str());
        const float f = install_->status.fraction();
        ImGui::ProgressBar(f < 0 ? -1.0f * static_cast<float>(ImGui::GetTime()) : f, ImVec2(-120, 0), install_->status.stage().c_str());
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel"), ImVec2(-1, 0))) install_->status.cancel = true;
    }

    // ---- available
    ImGui::Spacing();
    ImGui::SeparatorText(tr("Available on GitHub"));
    ImGui::BeginDisabled(fetch_ != nullptr);
    if (ImGui::SmallButton(fetch_ ? tr("Checking...") : tr("Refresh"))) startReleaseFetch();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", settings_.engineRepo.c_str());
    ImGui::SameLine();
    if (ImGui::Checkbox(tr("Show pre-releases"), &settings_.showPrereleases)) saveSettings();
    if (!releasesError_.empty()) ImGui::TextColored(badColor(), "%s", releasesError_.c_str());
    else if (releasesLoaded_ && releases_.empty()) hint(tr("The repository has no engine releases yet."));
    else if (!releasesLoaded_) hint(tr("Checking the releases on GitHub..."));

    for (const EngineRelease& r : releases_) {
        if (r.prerelease && !settings_.showPrereleases) continue;
        ImGui::PushID(r.tag.c_str());
        const bool installed = std::any_of(engines_.begin(), engines_.end(), [&](const EngineInstall& e) {
            return e.source == EngineInstall::Source::Release && Version::parse(e.version) == Version::parse(r.version);
        });
        const std::string header = r.title + (r.prerelease ? std::string("  [") + tr("pre-release") + "]" : std::string());
        const bool open = ImGui::TreeNodeEx("##rel", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding, "%s", header.c_str());
        // the right side of the row: date, size, state
        const float buttonW = 110.0f * ImGui::GetStyle().FontSizeBase / 16.0f;
        ImGui::SameLine(ImGui::GetContentRegionMax().x - buttonW - 260.0f * ImGui::GetStyle().FontSizeBase / 16.0f);
        ImGui::TextDisabled("%s", r.date.substr(0, 10).c_str());
        ImGui::SameLine();
        if (r.archive) ImGui::TextDisabled("%s", formatSize(r.archive->size).c_str());
        ImGui::SameLine(ImGui::GetContentRegionMax().x - buttonW);
        if (installed) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(goodColor(), "%s", tr("Installed"));
        } else if (!r.archive) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", tr("No build here"));
            ImGui::SetItemTooltip("%s", trf("This release has no build for {}", platformId()).c_str());
        } else {
            ImGui::BeginDisabled(install_ != nullptr);
            if (primaryButton(tr("Install"), ImVec2(buttonW, 0))) startInstall(r);
            ImGui::EndDisabled();
        }
        if (open) {
            ImGui::Indent();
            if (r.notes.empty()) hint(tr("No release notes."));
            else ImGui::TextWrapped("%s", r.notes.c_str());
            if (!r.htmlUrl.empty() && ImGui::TextLink(tr("Open on GitHub"))) SDL_OpenURL(r.htmlUrl.c_str());
            ImGui::Unindent();
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

// ============================================================================ Settings

void HubApp::drawPackages() {
    heading(tr("Packages"));
    hint(tr("Free packages from the engine's package registry, each in its own repository. Install them into a project in the editor: Window > Package Manager > Registry."));
    ImGui::Spacing();
    if (!packagesLoaded_ && !packageFetch_) startPackageFetch();
    ImGui::SetNextItemWidth(320);
    ImGui::InputTextWithHint("##pkgfilter", tr("Search"), packageFilter_, sizeof(packageFilter_));
    ImGui::SameLine();
    std::vector<std::string> categories;
    for (const RegistryPackage& p : packages_)
        if (std::find(categories.begin(), categories.end(), p.category) == categories.end()) categories.push_back(p.category);
    std::sort(categories.begin(), categories.end());
    ImGui::SetNextItemWidth(200);
    if (ImGui::BeginCombo("##pkgcategory", packageCategory_.empty() ? tr("All categories") : packageCategory_.c_str())) {
        if (ImGui::Selectable(tr("All categories"), packageCategory_.empty())) packageCategory_.clear();
        for (const std::string& c : categories)
            if (ImGui::Selectable(c.c_str(), c == packageCategory_)) packageCategory_ = c;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(packageFetch_ != nullptr);
    if (ImGui::Button(tr("Refresh"))) startPackageFetch();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(tr("Publish a package..."))) {
        std::string page = registryUrl();
        // https://raw.githubusercontent.com/<owner>/<repo>/<branch>/index.json -> the repository's page
        const std::string raw = "https://raw.githubusercontent.com/";
        if (page.starts_with(raw)) {
            const std::string rest = page.substr(raw.size());
            const size_t a = rest.find('/'), b = a == std::string::npos ? a : rest.find('/', a + 1);
            if (b != std::string::npos) page = "https://github.com/" + rest.substr(0, b) + "#adding-a-package";
        }
        SDL_OpenURL(page.c_str());
    }
    ImGui::Spacing();

    if (packageFetch_ && packages_.empty()) {
        ImGui::TextDisabled("%s", tr("Loading the package registry..."));
        return;
    }
    if (!packagesError_.empty()) {
        ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s", trf("Cannot read the package registry: {}", packagesError_).c_str());
        return;
    }
    if (packagesLoaded_ && packages_.empty()) {
        hint(tr("The registry has no packages yet."));
        return;
    }

    std::vector<std::string> engineVersions;
    for (const EngineInstall& e : engines_)
        if (!e.version.empty()) engineVersions.push_back(e.version);
    const std::string filter = lower(packageFilter_);
    auto hit = [&](const std::string& text) { return lower(text).find(filter) != std::string::npos; };
    if (ImGui::BeginTable("packages", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX)) {
        ImGui::TableSetupColumn(tr("Package"), ImGuiTableColumnFlags_WidthStretch, 0.52f);
        ImGui::TableSetupColumn(tr("Version"), ImGuiTableColumnFlags_WidthStretch, 0.16f);
        ImGui::TableSetupColumn(tr("Author"), ImGuiTableColumnFlags_WidthStretch, 0.14f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, 0.18f);
        ImGui::TableHeadersRow();
        for (const RegistryPackage& p : packages_) {
            if (!packageCategory_.empty() && p.category != packageCategory_) continue;
            bool match = filter.empty() || hit(p.id) || hit(p.displayName) || hit(p.description);
            for (const std::string& k : p.keywords) match = match || hit(k);
            if (!match) continue;
            ImGui::PushID(p.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(p.displayName.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%s", p.id.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", p.description.c_str());
            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            const PackageVersion* fits = p.newestFor(engineVersions);
            const PackageVersion& newest = p.versions.front();
            ImGui::TextUnformatted(newest.version.c_str());
            if (!newest.engine.empty()) ImGui::TextDisabled("%s", trf("engine {}", newest.engine).c_str());
            if (!engineVersions.empty() && !fits) ImGui::TextColored(ImVec4(1, 0.8f, 0.35f, 1), "%s", tr("not for your engines"));
            else if (fits && fits != &newest) ImGui::TextColored(ImVec4(1, 0.8f, 0.35f, 1), "%s", trf("{} for your engines", fits->version).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(p.author.c_str());
            if (!p.license.empty()) ImGui::TextDisabled("%s", p.license.c_str());
            if (p.keyRevoked) {
                ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s", tr("key revoked"));
                const std::string why = p.revokedDate + (p.revokedDate.empty() || p.revokedReason.empty() ? "" : ": ") + p.revokedReason;
                ImGui::SetItemTooltip("%s\n%s\n%s", tr("The key this package is signed with is not trusted any more: the editor does not install it until its author signs it with a new one."),
                                      why.c_str(), p.publicKey.c_str());
            } else if (!p.publicKey.empty()) {
                ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.45f, 1), "%s", tr("signed"));
                ImGui::SetItemTooltip("%s", p.publicKey.c_str());
            }
            ImGui::TableNextColumn();
            const std::string docs = p.documentation.empty() ? p.repository : p.documentation;
            // only web pages: a registry is someone else's file
            if (docs.starts_with("https://") && ImGui::TextLink(tr("Documentation"))) SDL_OpenURL(docs.c_str());
            if (p.repository.starts_with("https://") && ImGui::TextLink(tr("Repository"))) SDL_OpenURL(p.repository.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void HubApp::drawSettings() {
    heading(tr("Settings"));
    ImGui::Spacing();
    const float labelW = 200.0f * ImGui::GetStyle().FontSizeBase / 16.0f;
    const float browseW = ImGui::CalcTextSize(tr("Browse...")).x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
    auto label = [&](const char* text) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        ImGui::SameLine(labelW);
    };

    ImGui::SeparatorText(tr("General"));
    label(tr("Language"));
    ImGui::SetNextItemWidth(220);
    const Language* current = &languages().front();
    for (const Language& l : languages())
        if (l.code == language()) current = &l;
    if (ImGui::BeginCombo("##language", current->name.c_str())) {
        for (const Language& l : languages())
            if (ImGui::Selectable(l.name.c_str(), l.code == language())) {
                setLanguage(l.code);
                settings_.language = l.code;
                saveSettings();
            }
        ImGui::EndCombo();
    }
    label(tr("Interface scale"));
    ImGui::SetNextItemWidth(220);
    float scale = settings_.uiScale;
    if (ImGui::SliderFloat("##scale", &scale, 0.75f, 2.0f, "%.2f") ) settings_.uiScale = scale;
    if (ImGui::IsItemDeactivatedAfterEdit()) saveSettings();
    label(tr("New projects go to"));
    ImGui::SetNextItemWidth(-browseW);
    if (ImGui::InputText("##projloc", projectsLocationEdit_, sizeof(projectsLocationEdit_))) {
        settings_.projectsLocation = projectsLocationEdit_;
        saveSettings();
    }
    ImGui::SameLine();
    ImGui::PushID("projloc");
    if (ImGui::Button(tr("Browse..."))) browseFolder(kBrowseProjectsLocation);
    ImGui::PopID();
    if (settings_.projectsLocation != projectsLocationEdit_) {  // the folder dialog filled it in
        settings_.projectsLocation = projectsLocationEdit_;
        saveSettings();
    }

    ImGui::SeparatorText(tr("Engines"));
    label(tr("Engines folder"));
    ImGui::SetNextItemWidth(-browseW);
    ImGui::InputTextWithHint("##engdir", pathToUtf8(defaultEnginesDir()).c_str(), enginesDirEdit_, sizeof(enginesDirEdit_));
    ImGui::SameLine();
    ImGui::PushID("engdir");
    if (ImGui::Button(tr("Browse..."))) browseFolder(kBrowseEnginesDir);
    ImGui::PopID();
    if (settings_.enginesDir != enginesDirEdit_ && !ImGui::IsItemActive()) {
        settings_.enginesDir = enginesDirEdit_;
        saveSettings();
        refreshEngines();
    }
    ImGui::SetCursorPosX(labelW);
    hint(tr("Where the hub installs engines. Engines already installed stay in the old folder."));
    label(tr("Engine repository"));
    ImGui::SetNextItemWidth(320);
    ImGui::InputText("##repo", repoEdit_, sizeof(repoEdit_));
    if (ImGui::IsItemDeactivatedAfterEdit() && settings_.engineRepo != repoEdit_) {
        settings_.engineRepo = repoEdit_[0] ? repoEdit_ : kDefaultEngineRepo;
        copyTo(repoEdit_, sizeof(repoEdit_), settings_.engineRepo);
        saveSettings();
        releases_.clear();
        releasesLoaded_ = false;
        startReleaseFetch();
    }
    label(tr("GitHub token (optional)"));
    ImGui::SetNextItemWidth(320);
    ImGui::InputText("##token", tokenEdit_, sizeof(tokenEdit_), ImGuiInputTextFlags_Password);
    if (ImGui::IsItemDeactivatedAfterEdit() && settings_.githubToken != tokenEdit_) {
        settings_.githubToken = tokenEdit_;
        saveSettings();
        startReleaseFetch();
    }
    ImGui::SetCursorPosX(labelW);
    hint(tr("Only needed when GitHub's limit of 60 requests an hour is reached, or for a private repository. Kept in plain text in the hub's settings file."));

    ImGui::SeparatorText(tr("Packages"));
    label(tr("Package registry"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##registry", kDefaultPackageRegistry, registryEdit_, sizeof(registryEdit_));
    if (ImGui::IsItemDeactivatedAfterEdit() && settings_.packageRegistry != registryEdit_) {
        settings_.packageRegistry = registryEdit_;
        saveSettings();
        packages_.clear();
        packagesLoaded_ = false;
    }
    ImGui::SetCursorPosX(labelW);
    hint(tr("The index.json of a package registry. Empty: the engine's public registry. Projects choose their own in the editor's Package Manager."));

    ImGui::SeparatorText(tr("About"));
    ImGui::TextUnformatted(trf("Multi Engine Hub {}", kHubVersion).c_str());
    ImGui::TextDisabled("%s", pathToUtf8(settingsFile_).c_str());
    if (ImGui::Button(tr("Open settings folder"))) revealInFileManager(hubConfigDir());
    ImGui::SameLine();
    if (ImGui::Button(tr("Open logs folder"))) {
        std::error_code ec;
        fs::create_directories(logsDir(), ec);
        revealInFileManager(logsDir());
    }
}

}  // namespace hub
