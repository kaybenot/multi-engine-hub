#pragma once
// The hub's window: projects, engines and settings.
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

#include "core/Engines.h"
#include "core/Job.h"
#include "core/Packages.h"
#include "core/Process.h"
#include "core/Projects.h"
#include "core/Releases.h"
#include "core/Settings.h"

namespace hub {

class HubApp {
public:
    ~HubApp();
    void init(SDL_Window* window);
    void draw();  // one frame of UI
    void onFocusGained();
    bool busy() const;  // background work running: keep drawing frames
    float uiScale() const { return settings_.uiScale; }
    void showPage(const std::string& name);  // "projects", "engines", "packages", "settings" (--page)

private:
    enum class Page { Projects, Engines, Packages, Settings };

    // ---- state shared with worker threads
    struct ReleaseFetch {
        std::mutex mutex;
        std::vector<EngineRelease> releases;
        std::string error;
        bool done = false;
        std::atomic<bool> cancel{false};
    };
    struct PackageFetch {
        std::mutex mutex;
        std::vector<RegistryPackage> packages;
        std::string error;
        bool done = false;
    };
    struct ProjectScan {
        std::mutex mutex;
        std::vector<ProjectInfo> result;
        bool done = false;
    };
    struct Install {
        EngineRelease release;
        JobStatus status;
        std::atomic<bool> finished{false};
        bool ok = false;
        std::string error;
        std::string openAfter;  // a project to open with it once installed
    };
    struct Clone {
        std::string url, folder;
        std::string engineVersion;  // set when this is an engine's source (else a project)
        JobStatus status;
        std::atomic<bool> finished{false};
        bool ok = false;
        std::string error;
    };
    struct Creating {  // `editor --create-project` running
        std::unique_ptr<Process> process;
        std::filesystem::path folder;
        std::filesystem::path log;
        std::string engineRoot;
        bool local = false;
        double startedAt = 0;
    };
    struct Launched {
        std::unique_ptr<Process> process;
        std::string project;
        std::string engine;
    };

    // ---- pages and dialogs
    void drawSidebar(float width);
    void drawProjects();
    void drawEngines();
    void drawPackages();
    void drawSettings();
    void drawNewProjectDialog();
    void drawCloneDialog();
    void drawSourceDialog();
    void drawDeleteDialog();
    void drawMissingEngineDialog();
    void drawUpgradeDialog();
    void drawMessageDialog();
    void drawToast();

    // ---- actions
    void saveSettings();
    void refreshEngines();
    void startReleaseFetch();
    void pollReleaseFetch();
    void startPackageFetch();
    void pollPackageFetch();
    std::string registryUrl() const;
    void startProjectScan();
    void pollProjectScan();
    void openProject(const ProjectInfo& project, const EngineInstall* chosen = nullptr, bool confirmed = false);
    void launchEditor(const EngineInstall& engine, const std::string& projectFolder);
    void startInstall(const EngineRelease& release, const std::string& openAfter = {});
    void pollInstall();
    void startClone(const std::string& url, const std::string& folder, const std::string& engineVersion = {});
    void pollClone();
    void pollCreating();
    void pollLaunched();
    void addExistingProject(const std::string& folder);
    void addLocalEngine(const std::string& folder);
    void browseFolder(int purpose);  // SDL folder dialog; the answer arrives on another thread
    void pollBrowse();
    void showMessage(const std::string& title, const std::string& text);
    void toast(const std::string& text);
    const EngineInstall* engineForProject(const ProjectInfo& project) const;
    const EngineRelease* releaseFor(const std::string& version) const;
    std::filesystem::path logsDir() const;

    SDL_Window* window_ = nullptr;
    std::filesystem::path settingsFile_;
    HubSettings settings_;
    Page page_ = Page::Projects;

    std::vector<EngineInstall> engines_;
    std::vector<ProjectInfo> projects_;
    std::vector<EngineRelease> releases_;
    std::string releasesError_;
    bool releasesLoaded_ = false;
    double releasesFetchedAt_ = -1e9;
    std::shared_ptr<ReleaseFetch> fetch_;
    std::vector<RegistryPackage> packages_;  // the package registry (Packages page)
    std::string packagesError_;
    bool packagesLoaded_ = false;
    std::shared_ptr<PackageFetch> packageFetch_;
    char packageFilter_[128] = "";
    std::string packageCategory_;  // empty: all
    char registryEdit_[512] = "";
    std::shared_ptr<ProjectScan> scan_;
    double scannedAt_ = -1e9;
    double enginesScannedAt_ = -1e9;
    std::shared_ptr<Install> install_;
    std::shared_ptr<Clone> clone_;
    std::optional<Creating> creating_;
    std::vector<Launched> launched_;
    // worker threads; finished ones are joined each frame
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<Worker> workers_;
    template <typename Fn>
    void spawn(Fn fn) {
        auto done = std::make_shared<std::atomic<bool>>(false);
        workers_.push_back({std::thread([fn = std::move(fn), done]() mutable {
                                fn();
                                *done = true;
                            }),
                            done});
    }
    void reapWorkers();

    // dialogs
    bool openNewProject_ = false, openClone_ = false, openDelete_ = false, openMissing_ = false, openUpgrade_ = false, openMessage_ = false, openSource_ = false;
    std::string sourceVersion_;  // the engine version whose source the source dialog clones
    char newName_[128] = "";
    char newLocation_[1024] = "";
    int newEngine_ = 0;
    int newGameType_ = 0;
    std::vector<ProjectPreset> newPresets_;  // of the chosen engine
    std::string newPresetsOf_;               // that engine's folder (and the language), empty: not read yet
    std::string newPreset_;                  // the chosen id
    bool newGit_ = true;
    std::string newError_;
    char cloneUrl_[1024] = "";
    char cloneLocation_[1024] = "";
    std::string deleteFolder_, deleteName_;
    char deleteConfirm_[128] = "";
    bool deletePermanently_ = false;  // skip the recycle bin
    ProjectInfo pending_;          // the project of the missing-engine / upgrade dialogs
    std::string pendingEngineRoot_;
    std::string messageTitle_, messageText_;
    char filter_[128] = "";
    std::string toast_;
    double toastAt_ = -1e9;
    char tokenEdit_[256] = "";
    char repoEdit_[128] = "";
    char enginesDirEdit_[1024] = "";
    char projectsLocationEdit_[1024] = "";

    // folder dialog (SDL calls back on any thread)
    struct BrowseResult {
        std::mutex mutex;
        int purpose = 0;
        std::string folder;
        bool ready = false;
    };
    std::shared_ptr<BrowseResult> browse_ = std::make_shared<BrowseResult>();
};

}  // namespace hub
