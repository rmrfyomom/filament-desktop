#pragma once

#include "wm/Types.h"

#include <functional>
#include <optional>
#include <vector>

namespace fd {

// One toplevel surface as the window manager sees it. Rendering never lives here: the scene
// reads this state every frame and animates towards it.
struct Window {
    WindowId id = kNoWindow;
    std::string appId;
    std::string title;
    Rect rect;                 // current geometry (logical points)
    Rect restoreRect;          // geometry before maximize
    Rect fullscreenRestore;    // geometry before fullscreen
    int workspace = 0;
    bool clientDecorated = false;
    bool minimized = false;
    bool maximized = false;
    bool fullscreen = false;   // covers the whole output, no decorations
    float minW = 320, minH = 200;
};

// Compositor-independent window management policy: stacking, focus, workspaces, geometry.
// A Wayland backend calls addWindow/removeWindow when xdg_toplevels come and go; the shell
// calls the rest in response to user input.
class WindowManager {
public:
    static constexpr int kWorkspaceCount = 4;

    // Callbacks towards the client backend (configure sizes, activation, close requests).
    struct Hooks {
        std::function<void(WindowId, float w, float h)> configure;
        std::function<void(WindowId, bool)> activated;
        std::function<void(WindowId)> requestClose;
    };
    void setHooks(Hooks h) { mHooks = std::move(h); }

    void setWorkArea(Rect area) { mWorkArea = area; }
    void setOutput(Rect output);                 // the whole screen: where fullscreen windows go
    Rect workArea() const { return mWorkArea; }

    // ---- lifecycle (called by the backend)
    WindowId addWindow(std::string const& appId, std::string const& title, float w, float h);
    void removeWindow(WindowId id);

    // ---- policy (called by the shell)
    void close(WindowId id);                     // asks the client politely
    void focus(WindowId id);                     // raise + activate, switches workspace if needed
    void clearFocus();
    void move(WindowId id, float x, float y);
    void resize(WindowId id, Rect r);
    void adoptSize(WindowId id, float w, float h);   // the client picked this size itself: no configure
    void setTitle(WindowId id, std::string const& title);
    void setAppId(WindowId id, std::string const& appId);
    void setMinimized(WindowId id, bool minimized);
    void toggleMaximized(WindowId id);
    // Also what a client's xdg_toplevel.set_fullscreen / unset_fullscreen ends up calling.
    void setFullscreen(WindowId id, bool fullscreen);
    void toggleFullscreen(WindowId id);
    void switchWorkspace(int ws);
    void moveToWorkspace(WindowId id, int ws);
    void fitToWorkArea();                        // keep every window reachable after the area changes

    // ---- queries
    Window* find(WindowId id);
    Window const* find(WindowId id) const;
    std::vector<WindowId> const& stack() const { return mStack; }   // bottom -> top
    int stackIndex(WindowId id) const;
    WindowId focused() const { return mFocused; }
    std::string focusedApp() const;
    int workspace() const { return mWorkspace; }
    std::vector<WindowId> windowsOfApp(std::string const& appId) const;
    int windowCountOn(int ws) const;
    WindowId topmostOn(int ws, std::string const* appId = nullptr) const;
    uint64_t revision() const { return mRevision; }

private:
    Rect placeNew(float w, float h);
    void raise(WindowId id);
    void setFocused(WindowId id);
    void bump() { ++mRevision; }

    std::vector<Window> mWindows;
    std::vector<WindowId> mStack;
    WindowId mFocused = kNoWindow;
    WindowId mNextId = 1;
    int mWorkspace = 0;
    int mCascade = 0;
    Rect mWorkArea{ 0, 0, 1440, 900 };
    Rect mOutput{ 0, 0, 1440, 900 };
    uint64_t mRevision = 0;
    Hooks mHooks;
};

} // namespace fd
