#pragma once

#include "shell/Host.h"

#include <SDL3/SDL.h>

namespace fd {

std::unique_ptr<Rasterizer> createMacRasterizer();

// The macOS test stage: the desktop in an SDL window, rendered with Metal, with mock clients
// (MockBackend) standing in for Wayland apps. Lets the whole UI be developed and tested
// without building a Linux system.
class MacHost final : public Host {
public:
    MacHost(SDL_Window* window, void* metalLayer);
    ~MacHost() override;

    filament::Engine::Backend backend() const override { return filament::Engine::Backend::METAL; }
    filament::SwapChain* createSwapChain(filament::Engine& engine, uint64_t flags) override;
    Output output() const override;
    void setCursor(CursorShape shape) override;
    std::string resourceDir() const override;
    std::unique_ptr<Rasterizer> createRasterizer() override { return createMacRasterizer(); }
    std::unique_ptr<ClientBackend> createBackend(WindowManager& wm, Gfx& gfx, Rasterizer& raster) override;
    std::vector<AppInfo> apps() override;

private:
    SDL_Window* mWindow;
    void* mLayer;
    SDL_Cursor* mCursors[7] = {};
};

} // namespace fd
