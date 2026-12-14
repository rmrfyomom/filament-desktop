#pragma once

#include "Listener.h"
#include "shell/ClientBackend.h"
#include "wm/Types.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

struct wl_display;
struct wlr_output;
struct wlr_allocator;
struct wlr_buffer;
struct wlr_renderer;
struct wlr_seat;
struct wlr_xdg_toplevel;
struct wlr_xdg_popup;
struct wlr_xdg_toplevel_decoration_v1;
struct wlr_surface;
struct wlr_xdg_shell;
namespace filament { class Texture; }

namespace fd {

class Gfx;
class GpuPlatform;
class WindowManager;

// The Wayland side of the compositor: real clients behind the shell's ClientBackend interface.
//  - xdg-shell toplevels become WindowManager windows (map / unmap), with titles, app ids,
//    fullscreen / maximize / minimize requests and client-side move / resize;
//  - every frame, each window whose surfaces changed has its surface tree (the toplevel, its
//    subsurfaces and popups) composited into one picture of its window geometry, which goes
//    into a Filament texture the shell shows pixel for pixel. With a GPU, wlroots composites
//    into a GPU buffer that Filament samples directly (clients hand over dmabufs: nothing
//    passes through the CPU); without one, shared-memory pixels are blended with pixman and
//    uploaded;
//  - pointer and keyboard input arrive from the shell in surface coordinates and go out
//    through the seat; the clipboard and server-side decorations are negotiated here.
class WaylandClients final : public ClientBackend {
public:
    // gpu / allocator: the GPU path (nullptr: shared memory and the CPU)
    WaylandClients(wl_display* display, wlr_renderer* renderer, wlr_allocator* allocator, GpuPlatform* gpu,
                   wlr_seat* seat, WindowManager& wm, Gfx& gfx, std::vector<AppInfo> apps);
    ~WaylandClients() override;

    void dispatch() override;
    void launch(AppInfo const& app) override;
    void configure(WindowId id, float w, float h) override;
    void setActivated(WindowId id, bool active) override;
    void requestClose(WindowId id) override;
    void pointerEnter(WindowId id, float x, float y) override { pointerMotion(id, x, y); }
    void pointerMotion(WindowId id, float x, float y) override;
    void pointerButton(WindowId id, uint32_t button, bool pressed) override;
    void pointerAxis(WindowId id, float dx, float dy) override;
    void pointerLeave(WindowId id) override;
    void key(WindowId id, uint32_t keycode, bool pressed) override;
    filament::Texture* contentTexture(WindowId id) override;

    // after each output frame: let clients draw their next one
    void framePresented();
    void sampled(wlr_output* output);
    void setPreferDark(bool dark) override;

private:
    struct Toplevel;
    struct Popup;
    void onNewToplevel(wlr_xdg_toplevel* xdg);
    void onNewPopup(wlr_xdg_popup* popup);
    void onMap(Toplevel& t);
    void onUnmap(Toplevel& t);
    void composite(Toplevel& t);
    bool compositeCpu(Toplevel& t, int width, int height, int scale);
    bool compositeGpu(Toplevel& t, int width, int height, int scale);
    void retireContent(Toplevel& t);
    void finishGpuWork();
    Toplevel* find(WindowId id);
    std::string dockIdFor(std::string const& waylandAppId) const;
    void applyDecoration(Toplevel& t);

    wlr_renderer* mRenderer;
    wlr_allocator* mAllocator;
    GpuPlatform* mGpu;
    bool mGpuPending = false;   // composited this frame: wait before Filament samples it
    wlr_seat* mSeat;
    WindowManager& mWm;
    Gfx& mGfx;
    std::vector<AppInfo> mApps;

    ::wlr_xdg_shell* mXdgShell = nullptr;
    Listener mNewToplevel, mNewPopup, mNewDecoration, mSetSelection, mSetPrimary;
    std::vector<std::unique_ptr<Toplevel>> mToplevels;
    std::vector<std::unique_ptr<Popup>> mPopups;
    struct Retired {
        filament::Texture* tex = nullptr;
        wlr_buffer* buffer = nullptr;   // GPU path: the window's buffer and its EGL image
        void* image = nullptr;
        int frames = 0;
    };
    std::vector<Retired> mRetired;   // kept until no longer drawn
    std::vector<std::string> mPendingLaunches;                   // dock ids, oldest first
};

} // namespace fd
