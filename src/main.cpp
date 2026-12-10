#include "app/Shell.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

// Usage:
//   FilamentDesktop [--size WxH] [--fullscreen] [--launch app[:fullscreen]]... [--autoplay]
//                   [--screenshot out.png [--at t1,t2,...] [--quit]]
int main(int argc, char** argv) {
    // Filament reports failed checks as exceptions (possibly on its render thread): say why
    // before aborting.
    std::set_terminate([] {
        if (auto e = std::current_exception()) {
            try { std::rethrow_exception(e); }
            catch (std::exception const& x) { std::fprintf(stderr, "fatal: %s\n", x.what()); }
            catch (...) { std::fprintf(stderr, "fatal: unknown exception\n"); }
        }
        std::fflush(stderr);
        std::abort();
    });
    fd::ShellOptions options;
    int reqW = 0, reqH = 0;
    bool hostFullscreen = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--autoplay") options.autoplay = true;
        else if (a == "--quit") options.quitAfterScreenshot = true;
        else if (a == "--screenshot" && i + 1 < argc) options.screenshotPath = argv[++i];
        else if (a == "--at" && i + 1 < argc) {
            // comma separated list of times in seconds
            options.screenshotAt.clear();
            std::string list = argv[++i];
            size_t pos = 0;
            while (pos <= list.size()) {
                size_t next = list.find(',', pos);
                if (next == std::string::npos) next = list.size();
                options.screenshotAt.push_back(float(std::atof(list.substr(pos, next - pos).c_str())));
                pos = next + 1;
            }
        }
        else if (a == "--size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &reqW, &reqH);
        else if (a == "--fullscreen") hostFullscreen = true;          // the desktop itself, on this Mac
        else if (a == "--launch" && i + 1 < argc) options.launch.push_back(argv[++i]);   // app id[:fullscreen]
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    // Default to 1440x900 points, shrunk to fit the display.
    int w = 1440, h = 900;
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable)) {
        w = std::min(w, int(usable.w * 0.92f));
        h = std::min(h, int(usable.h * 0.92f));
    }
    if (reqW > 0 && reqH > 0) { w = reqW; h = reqH; }

    SDL_Window* window = SDL_CreateWindow("Filament Desktop", w, h,
                                          SDL_WINDOW_METAL | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE |
                                              (hostFullscreen ? SDL_WINDOW_FULLSCREEN : 0));
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 960, 640);
    SDL_MetalView metalView = SDL_Metal_CreateView(window);
    void* layer = SDL_Metal_GetLayer(metalView);

    fd::Shell shell;
    if (!shell.init(window, layer, options)) {
        std::fprintf(stderr, "failed to initialise the renderer\n");
        return 1;
    }

    Uint64 last = SDL_GetTicksNS();
    while (!shell.quitRequested()) {
        Uint64 frameStart = SDL_GetTicksNS();
        SDL_Event e;
        while (SDL_PollEvent(&e)) shell.handleEvent(e);
        Uint64 now = SDL_GetTicksNS();
        float dt = std::min(float(double(now - last) * 1e-9), 1.0f / 15.0f);
        last = now;
        shell.frame(dt);

        // Pace to the display's refresh rate: Filament skips frames instead of blocking when
        // the GPU is busy, so without this the loop would spin.
        float hz = 60.0f;
        if (SDL_DisplayMode const* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)))
            if (mode->refresh_rate > 1.0f) hz = mode->refresh_rate;
        Uint64 budget = Uint64(1e9 / hz);
        Uint64 spent = SDL_GetTicksNS() - frameStart;
        if (spent < budget) SDL_DelayPrecise(budget - spent);
    }

    shell.shutdown();
    SDL_Metal_DestroyView(metalView);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
