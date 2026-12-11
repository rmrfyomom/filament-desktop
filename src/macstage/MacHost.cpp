#include "MacHost.h"

#include "MockBackend.h"

#include <filament/Engine.h>

namespace fd {

MacHost::MacHost(SDL_Window* window, void* metalLayer) : mWindow(window), mLayer(metalLayer) {
    SDL_SystemCursor ids[] = { SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_EW_RESIZE,
                               SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_NWSE_RESIZE, SDL_SYSTEM_CURSOR_NESW_RESIZE,
                               SDL_SYSTEM_CURSOR_MOVE };
    for (int i = 0; i < 7; ++i) mCursors[i] = SDL_CreateSystemCursor(ids[i]);
}

MacHost::~MacHost() {
    for (auto* c : mCursors)
        if (c) SDL_DestroyCursor(c);
}

filament::SwapChain* MacHost::createSwapChain(filament::Engine& engine, uint64_t flags) {
    return engine.createSwapChain(mLayer, flags);
}

Host::Output MacHost::output() const {
    int pw = 0, ph = 0, lw = 0, lh = 0;
    SDL_GetWindowSizeInPixels(mWindow, &pw, &ph);
    SDL_GetWindowSize(mWindow, &lw, &lh);
    return { pw, ph, float(lw), float(lh) };
}

void MacHost::setCursor(CursorShape shape) {
    if (SDL_Cursor* c = mCursors[int(shape)]) SDL_SetCursor(c);
}

std::string MacHost::resourceDir() const {
    char const* base = SDL_GetBasePath();
    return base ? base : ".";
}

std::unique_ptr<ClientBackend> MacHost::createBackend(WindowManager& wm, Gfx& gfx, Rasterizer& raster) {
    return std::make_unique<MockBackend>(wm, gfx, raster, resourceDir());
}

std::vector<AppInfo> MacHost::apps() {
    // Linux apps, with the icons a Linux desktop shows (Papirus theme, see
    // scripts/fetch-icons.sh). Paths are relative to the resource folder; missing icons fall
    // back to generated art from the symbol and colours.
    return {
        // id, name, fallback symbol + colours + shape, default window size, icon
        { "files", "Files", "folder.fill", 0x79c2ff, 0x2f74f0, IconShape::RoundedSquare, 820, 520, "icons/files.svg" },
        { "chrome", "Google Chrome", "globe.americas.fill", 0x6ee7d8, 0x1f9e8f, IconShape::Circle, 1000, 620,
          "icons/chrome.svg" },
        { "firefox", "Firefox", "flame.fill", 0xffb36b, 0xe8590c, IconShape::Circle, 1000, 620, "icons/firefox.svg" },
        { "ghostty", "Ghostty", "terminal.fill", 0x5b6474, 0x1c2030, IconShape::Squircle, 720, 460, "icons/ghostty.svg" },
        { "vscode", "Visual Studio Code", "chevron.left.forwardslash.chevron.right", 0x8fd0ff, 0x1d63ed,
          IconShape::RoundedSquare, 1000, 640, "icons/vscode.svg" },
        { "docker", "Docker", "shippingbox.fill", 0x8fd0ff, 0x1d63ed, IconShape::Circle, 900, 560, "icons/docker.svg" },
        { "obsidian", "Obsidian", "diamond.fill", 0xb79cff, 0x6c3fd1, IconShape::Hexagon, 880, 580, "icons/obsidian.svg" },
        { "blender", "Blender", "circle.circle.fill", 0xffb36b, 0xe87d0d, IconShape::Circle, 1000, 620,
          "icons/blender.svg" },
        { "spotify", "Spotify", "music.note", 0x8af5a8, 0x1fb954, IconShape::Circle, 760, 480, "icons/spotify.svg" },
        { "discord", "Discord", "message.fill", 0x9aa5ff, 0x5865f2, IconShape::Circle, 900, 600, "icons/discord.svg" },
        { "telegram", "Telegram", "paperplane.fill", 0x8fd0ff, 0x2aa1da, IconShape::Circle, 760, 560,
          "icons/telegram.svg" },
        { "settings", "Settings", "gearshape.fill", 0xc3c7d2, 0x6b7184, IconShape::Bare, 700, 500, "icons/settings.svg" },
        { "trash", "Trash", "trash.fill", 0xdfe3ea, 0x9aa1b1, IconShape::Bare, 640, 420, "icons/trash.svg" },
    };
}

} // namespace fd
