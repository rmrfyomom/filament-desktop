#include "MacHost.h"
#include "shell/Options.h"
#include "shell/Shell.h"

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
namespace {

uint32_t modsOf(SDL_Keymod m) {
    return (m & SDL_KMOD_SHIFT ? fd::kModShift : 0) | (m & SDL_KMOD_CTRL ? fd::kModCtrl : 0) |
           (m & SDL_KMOD_ALT ? fd::kModAlt : 0) | (m & SDL_KMOD_GUI ? fd::kModSuper : 0);
}

uint32_t keyOf(SDL_Keycode k) {
    switch (k) {
        case SDLK_LEFT: return fd::kKeyLeft;
        case SDLK_RIGHT: return fd::kKeyRight;
        case SDLK_UP: return fd::kKeyUp;
        case SDLK_DOWN: return fd::kKeyDown;
        case SDLK_ESCAPE: return fd::kKeyEscape;
        case SDLK_RETURN: return fd::kKeyReturn;
        case SDLK_TAB: return fd::kKeyTab;
        case SDLK_BACKSPACE: return fd::kKeyBackspace;
        case SDLK_KP_PLUS: return fd::kKeyKpPlus;
        case SDLK_KP_MINUS: return fd::kKeyKpMinus;
        case SDLK_KP_0: return fd::kKeyKp0;
        default: return k < 0x80 ? uint32_t(k) : fd::kKeyOther;   // SDL keycodes are ASCII for printable keys
    }
}

uint32_t buttonOf(Uint8 b) {
    return b == SDL_BUTTON_RIGHT ? fd::kButtonRight : b == SDL_BUTTON_MIDDLE ? fd::kButtonMiddle : fd::kButtonLeft;
}

// SDL events -> the shell's input.
void handleEvent(fd::Shell& shell, SDL_Event const& e) {
    switch (e.type) {
        case SDL_EVENT_QUIT: shell.key({ 'q', fd::kModSuper, 0, true }); break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESIZED: shell.outputChanged(); break;
        case SDL_EVENT_MOUSE_MOTION: shell.pointerMotion(e.motion.x, e.motion.y); break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            shell.pointerButton(buttonOf(e.button.button), e.type == SDL_EVENT_MOUSE_BUTTON_DOWN, modsOf(SDL_GetModState()));
            break;
        case SDL_EVENT_MOUSE_WHEEL: shell.pointerAxis(-e.wheel.x * 10.0f, -e.wheel.y * 10.0f); break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE: shell.pointerLeave(); break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            shell.key({ keyOf(e.key.key), modsOf(e.key.mod), uint32_t(e.key.scancode), e.type == SDL_EVENT_KEY_DOWN });
            break;
        default: break;
    }
}

} // namespace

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
    std::vector<std::string> rest;
    fd::ShellOptions options = fd::parseShellOptions(argc, argv, rest);
    int reqW = 0, reqH = 0;
    bool hostFullscreen = false;
    for (size_t i = 0; i < rest.size(); ++i) {
        if (rest[i] == "--size" && i + 1 < rest.size()) std::sscanf(rest[++i].c_str(), "%dx%d", &reqW, &reqH);
        else if (rest[i] == "--fullscreen") hostFullscreen = true;   // the desktop itself, on this Mac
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

    fd::MacHost host(window, layer);
    fd::Shell shell;
    if (!shell.init(host, options)) {
        std::fprintf(stderr, "failed to initialise the renderer\n");
        return 1;
    }

    Uint64 last = SDL_GetTicksNS();
    while (!shell.quitRequested()) {
        Uint64 frameStart = SDL_GetTicksNS();
        SDL_Event e;
        while (SDL_PollEvent(&e)) handleEvent(shell, e);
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
