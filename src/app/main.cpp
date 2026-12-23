// Multi Engine Hub: installs engine versions from GitHub Releases and opens each game project with its engine.
//   MultiEngineHub [--page projects|engines|packages|settings] [--screenshot <file.bmp> [--frames N]]
//   --screenshot: draws N frames (default 90), saves the window as a BMP and quits (documentation, checks in CI)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "HubApp.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>  // WinMain on Windows (the hub is a windowed program there: no console)
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include "core/Paths.h"
#include "Theme.h"

namespace {

#if !defined(_WIN32) && !defined(__APPLE__)
#include "HubIcon.inc"  // kHubIcon: assets/hub.png (CMakeLists.txt)

// Windows and macOS take the icon from the executable and the bundle.
void setWindowIcon(SDL_Window* window) {
    SDL_Surface* icon = SDL_LoadPNG_IO(SDL_IOFromConstMem(kHubIcon, sizeof(kHubIcon)), true);
    // not every desktop has window icons (Wayland without xdg-toplevel-icon): the hub works without one
    if (!icon || !SDL_SetWindowIcon(window, icon)) std::fprintf(stderr, "window icon: %s\n", SDL_GetError());
    SDL_DestroySurface(icon);
}
#endif

#include "DejaVuSans.inc"

// The system's UI font on Windows and macOS; everywhere else, and when it is missing, DejaVu Sans, which is compiled in:
// where Linux distributions keep their fonts differs, and Dear ImGui's built-in font has no Polish letters.
void loadFonts(float size) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    std::error_code ec;
    for (const char* path : {"C:/Windows/Fonts/segoeui.ttf", "/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/SFNS.ttf"}) {
        if (std::filesystem::exists(path, ec) && io.Fonts->AddFontFromFileTTF(path, size)) return;
    }
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;
    io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kDejaVuSans), static_cast<int>(sizeof(kDejaVuSans)), size, &config);
}

bool saveScreenshot(SDL_Renderer* renderer, const char* file) {
    SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
    if (!surface) return false;
    const bool ok = SDL_SaveBMP(surface, file);
    SDL_DestroySurface(surface);
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    std::string page, screenshot;
    int frames = 90;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--page") == 0 && i + 1 < argc) page = argv[++i];
        else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) screenshot = argv[++i];
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = std::atoi(argv[++i]);
    }

    SDL_SetHint(SDL_HINT_APP_NAME, "Multi Engine Hub");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "ERROR: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    const float displayScale = std::max(1.0f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
    SDL_Window* window = SDL_CreateWindow("Multi Engine Hub", static_cast<int>(1180 * displayScale), static_cast<int>(720 * displayScale),
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!window) {
        std::fprintf(stderr, "ERROR: SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
#if !defined(_WIN32) && !defined(__APPLE__)
    setWindowIcon(window);
#endif
    SDL_SetWindowMinimumSize(window, 760, 480);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        std::fprintf(stderr, "ERROR: SDL_CreateRenderer: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;  // nothing to remember: one full-window page
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    hub::HubApp app;
    app.init(window);
    if (!page.empty()) app.showPage(page);

    float appliedScale = -1.0f;
    bool running = true;
    int frame = 0;
    Uint64 lastInput = 0;
    while (running) {
        // idle: wait for input instead of drawing 60 frames a second (background work keeps frames coming)
        SDL_Event event;
        // and for a moment after input: ImGui spreads a quick click (press + release in one batch) over frames
        const bool active = app.busy() || frame < 3 || !screenshot.empty() || SDL_GetTicks() - lastInput < 1000;
        if (active ? SDL_PollEvent(&event) : SDL_WaitEventTimeout(&event, 500)) {
            lastInput = SDL_GetTicks();
            do {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT) running = false;
                if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window)) running = false;
                if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) app.onFocusGained();
            } while (SDL_PollEvent(&event));
        }
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(50);
            continue;
        }
        const float scale = displayScale * app.uiScale();
        if (std::fabs(scale - appliedScale) > 0.001f) {
            loadFonts(std::round(16.0f * scale));
            hub::applyTheme(scale);
            ImGui::GetStyle().FontSizeBase = std::round(16.0f * scale);
            appliedScale = scale;
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        app.draw();
        ImGui::Render();
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer, 36, 37, 40, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (!screenshot.empty() && ++frame >= frames) {
            const bool ok = saveScreenshot(renderer, screenshot.c_str());
            std::printf("%s %s\n", ok ? "screenshot:" : "ERROR: screenshot failed:", screenshot.c_str());
            running = false;
        } else if (screenshot.empty()) {
            ++frame;
        }
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
