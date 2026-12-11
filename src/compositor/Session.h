#pragma once

#include "Listener.h"
#include "shell/Host.h"

#include <memory>
#include <string>
#include <vector>

struct wl_display;
struct wlr_backend;
struct wlr_session;
struct wlr_renderer;
struct wlr_allocator;
struct wlr_output;
struct wlr_output_layout;
struct wlr_cursor;
struct wlr_xcursor_manager;
struct wlr_seat;
struct wlr_keyboard;
struct wlr_input_device;
struct wlr_buffer;

namespace fd {

class GpuPlatform;
class Shell;
class WaylandClients;

// The compositor's host: a real login session on Linux, through wlroots.
//  - owns the Wayland display, the backend (DRM/KMS + libinput via libseat), the seat and
//    the cursor;
//  - drives the shell from the output's frame events. With a GPU, Filament renders each frame
//    straight into the output's scanout buffer (GpuPlatform) and wlroots puts it on screen;
//    without one (a VM), the frame is read back and presented through pixman. The cursor is a
//    hardware cursor, or drawn on top;
//  - turns libinput events into the shell's input (pointer, scroll, keys with xkb) and keeps
//    the seat's keyboard and modifiers up to date for clients.
class Session final : public Host {
public:
    Session();
    ~Session() override;

    bool start();                  // backend, output, input; false if no session could be opened
    void run(Shell& shell);        // the event loop, until the shell asks to quit
    std::string const& socketName() const { return mSocket; }
    void setApps(std::vector<AppInfo> apps) { mApps = std::move(apps); }

    // ---- Host
    filament::Engine::Backend backend() const override { return filament::Engine::Backend::OPENGL; }
    filament::Engine* createEngine() override;
    filament::SwapChain* createSwapChain(filament::Engine& engine, uint64_t flags) override;
    void frameRendered(filament::Engine& engine, filament::Renderer& renderer, int width, int height) override;
    bool lowQuality() const override { return mLowQuality; }
    Output output() const override;
    void setCursor(CursorShape shape) override;
    std::string resourceDir() const override;
    std::unique_ptr<Rasterizer> createRasterizer() override;
    std::unique_ptr<ClientBackend> createBackend(WindowManager& wm, Gfx& gfx, Rasterizer& raster) override;
    std::vector<AppInfo> apps() override { return mApps; }

private:
    struct Keyboard;
    void onNewOutput(wlr_output* output);
    void onNewInput(wlr_input_device* device);
    void onFrame();
    void present();            // the CPU path: the read-back frame
    void renderGpuFrame(float dt);
    void* outputImage(wlr_buffer* buffer);   // the output buffer as an EGL image (cached)
    void pointerMoved(uint32_t timeMs);
    bool handleKey(Keyboard& kb, uint32_t keycode, bool pressed);

    wl_display* mDisplay = nullptr;
    wlr_backend* mBackend = nullptr;
    wlr_session* mSession = nullptr;
    wlr_renderer* mRenderer = nullptr;
    wlr_allocator* mAllocator = nullptr;
    wlr_output_layout* mLayout = nullptr;
    wlr_output* mOutput = nullptr;
    wlr_cursor* mCursor = nullptr;
    wlr_xcursor_manager* mXcursor = nullptr;
    wlr_seat* mSeat = nullptr;
    std::vector<std::unique_ptr<Keyboard>> mKeyboards;
    Listener mNewOutput, mNewInput, mOutputFrame, mOutputRequestState, mOutputDestroy;
    Listener mCursorMotion, mCursorMotionAbs, mCursorButton, mCursorAxis, mCursorFrame, mRequestCursor;
    std::string mSocket;

    Shell* mShell = nullptr;
    WaylandClients* mClients = nullptr;   // owned by the shell
    std::vector<AppInfo> mApps;
    float mScale = 1.0f;
    bool mLowQuality = false;
    double mLastFrame = 0;
    double mPerfStart = 0, mPerfBusy = 0;
    int mPerfFrames = 0;
    bool mShellReady = false;

    // the GPU path
    std::unique_ptr<GpuPlatform> mGpu;
    void* mImagesOf = nullptr;                                 // the swapchain they belong to
    std::vector<std::pair<wlr_buffer*, void*>> mOutputImages;   // its buffers as EGL images

    // the CPU path: the shell's last frame, read back from Filament (rows top-down, RGBA)
    std::vector<uint8_t> mFrame;
    int mFrameW = 0, mFrameH = 0;
    bool mFrameReady = false;
    filament::Engine* mEngine = nullptr;
};

} // namespace fd
