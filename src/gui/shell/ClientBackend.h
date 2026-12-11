#pragma once

#include "wm/Types.h"

#include <cstdint>
#include <functional>

namespace filament { class Texture; }

namespace fd {

class WindowManager;

// Where client surfaces come from. Today: MockBackend (fake toplevels, no content).
// Later: WaylandBackend, which runs a wl_display, implements wl_compositor / xdg_wm_base /
// wl_seat, and turns xdg_toplevels into WindowManager windows. Everything above this
// interface (window management, scene, input routing) stays the same.
class ClientBackend {
public:
    virtual ~ClientBackend() = default;

    // What a backend may tell the shell, set up by the shell when it creates the backend.
    struct ShellLink {
        float titleHeight = 32.0f;   // server-side title bar above each window's surface
        // the client settled on a surface size of its own (e.g. a minimum size): adopt it
        std::function<void(WindowId, float w, float h)> surfaceSize;
        // client-side decorations asked to move / resize the window (edges: WindowLayer bits)
        std::function<void(WindowId)> beginMove;
        std::function<void(WindowId, int edges)> beginResize;
    };
    void setShellLink(ShellLink link) { mShell = std::move(link); }

    // Process pending client requests. Called once per frame before the scene updates.
    virtual void dispatch() = 0;

    // Start an application. Wayland: fork/exec with WAYLAND_DISPLAY set; the window shows
    // up asynchronously when the client commits its first xdg_toplevel buffer.
    virtual void launch(AppInfo const& app) = 0;

    // WindowManager -> client protocol events.
    // Surface size in points: the window's content area (below the server-side title bar).
    virtual void configure(WindowId id, float w, float h) = 0;   // xdg_toplevel.configure
    virtual void setActivated(WindowId id, bool active) = 0;     // activated state
    virtual void requestClose(WindowId id) = 0;                  // xdg_toplevel.close

    // Seat events routed to the focused surface. Coordinates are surface-local points.
    virtual void pointerEnter(WindowId id, float x, float y) {}
    virtual void pointerMotion(WindowId id, float x, float y) {}
    virtual void pointerButton(WindowId id, uint32_t button, bool pressed) {}
    virtual void pointerAxis(WindowId id, float dx, float dy) {}   // scroll, in points
    virtual void pointerLeave(WindowId id) {}
    virtual void key(WindowId id, uint32_t keycode, bool pressed) {}   // keycode: KeyEvent::code

    // Output state clients render for: device pixels per point (wl_surface.preferred_buffer_scale
    // / fractional-scale) and the desktop colour scheme (xdg-desktop-portal color-scheme).
    virtual void setOutputScale(float scale) {}
    virtual void setPreferDark(bool dark) {}

    // GPU texture holding the window's latest committed buffer, or nullptr when the
    // client has not drawn anything yet (the scene then shows an empty window body).
    virtual filament::Texture* contentTexture(WindowId id) { return nullptr; }

protected:
    ShellLink mShell;
};

} // namespace fd
