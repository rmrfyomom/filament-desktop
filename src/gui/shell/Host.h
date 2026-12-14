#pragma once

#include "shell/ClientBackend.h"
#include "shell/Input.h"
#include "shell/Rasterizer.h"
#include "wm/Types.h"

#include <filament/Engine.h>

#include <memory>
#include <string>
#include <vector>

namespace filament { class Renderer; class SwapChain; }

namespace fd {

class Gfx;
class WindowManager;

// What the shell needs from wherever it runs. Two implementations:
//  - macstage: an SDL window on macOS (Metal), mock clients: the UI test bench;
//  - compositor: a real Wayland compositor on Linux (wlroots session, DRM/KMS output,
//    libinput, Wayland clients).
// The shell never talks to SDL, wlroots or the OS directly.
class Host {
public:
    virtual ~Host() = default;

    // ---- rendering
    virtual filament::Engine::Backend backend() const = 0;
    // A host may bring its own Filament platform (the compositor renders into scanout buffers).
    virtual filament::Engine* createEngine() { return filament::Engine::create(backend()); }
    virtual filament::SwapChain* createSwapChain(filament::Engine& engine, uint64_t flags) = 0;
    // Called after each rendered frame, inside beginFrame/endFrame: hosts that composite the
    // shell's picture themselves (the Linux compositor without a GPU) read it back here.
    virtual void frameRendered(filament::Engine& engine, filament::Renderer& renderer, int width, int height) {}
    // A slower machine (software rendering in a VM): drop the costly effects.
    virtual bool lowQuality() const { return false; }

    virtual float sceneScale() const { return lowQuality() ? 0.75f : 1.0f; }
    virtual int battery(bool& charging) const { return -1; }
    virtual int presentedFps() const { return -1; }

    // ---- output
    struct Output {
        int pixelW = 1440, pixelH = 900;      // device pixels
        float pointW = 1440, pointH = 900;    // logical size, before the user's UI scale
    };
    virtual Output output() const = 0;
    virtual void setCursor(CursorShape shape) {}

    // ---- the desktop's contents
    virtual std::string resourceDir() const = 0;
    virtual std::unique_ptr<Rasterizer> createRasterizer() = 0;
    virtual std::unique_ptr<ClientBackend> createBackend(WindowManager& wm, Gfx& gfx, Rasterizer& raster) = 0;
    virtual std::vector<AppInfo> apps() = 0;   // the dock
};

} // namespace fd
