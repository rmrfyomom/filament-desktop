#include "Session.h"

#include "GpuPlatform.h"
#include "GpuSync.h"
#include <sys/eventfd.h>
#include "LinuxRasterizer.h"
#include "WaylandClients.h"
#include "Wlr.h"
#include "shell/Shell.h"

#include <filament/Engine.h>
#include <filament/Renderer.h>
#include <filament/SwapChain.h>
#include <filament/Texture.h>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <string>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <unistd.h>
#include <xf86drm.h>

namespace fd {
namespace {

double nowSeconds() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}

// The GL renderer behind wlroots' renderer ("llvmpipe", "virgl", "AMD Radeon ...").
std::string glRendererOf(wlr_renderer* renderer) {
    if (!wlr_renderer_is_gles2(renderer)) return {};
    wlr_egl* egl = wlr_gles2_renderer_get_egl(renderer);
    EGLDisplay prevDisplay = eglGetCurrentDisplay();
    EGLContext prevContext = eglGetCurrentContext();
    EGLSurface prevDraw = eglGetCurrentSurface(EGL_DRAW), prevRead = eglGetCurrentSurface(EGL_READ);
    if (!eglMakeCurrent(wlr_egl_get_display(egl), EGL_NO_SURFACE, EGL_NO_SURFACE, wlr_egl_get_context(egl))) return {};
    auto getString = reinterpret_cast<unsigned char const* (*)(unsigned)>(eglGetProcAddress("glGetString"));
    unsigned char const* name = getString ? getString(0x1F01 /* GL_RENDERER */) : nullptr;
    std::string result = name ? reinterpret_cast<char const*>(name) : "";
    if (prevDisplay != EGL_NO_DISPLAY) eglMakeCurrent(prevDisplay, prevDraw, prevRead, prevContext);
    else eglMakeCurrent(wlr_egl_get_display(egl), EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    return result;
}

uint32_t shellMods(uint32_t m) {
    return (m & WLR_MODIFIER_SHIFT ? kModShift : 0) | (m & WLR_MODIFIER_CTRL ? kModCtrl : 0) |
           (m & WLR_MODIFIER_ALT ? kModAlt : 0) | (m & WLR_MODIFIER_LOGO ? kModSuper : 0);
}

// xkb keysym (unshifted) -> the shell's key
uint32_t shellKey(xkb_keysym_t s) {
    switch (s) {
        case XKB_KEY_Left: return kKeyLeft;
        case XKB_KEY_Right: return kKeyRight;
        case XKB_KEY_Up: return kKeyUp;
        case XKB_KEY_Down: return kKeyDown;
        case XKB_KEY_Escape: return kKeyEscape;
        case XKB_KEY_Return: return kKeyReturn;
        case XKB_KEY_Tab: return kKeyTab;
        case XKB_KEY_BackSpace: return kKeyBackspace;
        case XKB_KEY_KP_Add: return kKeyKpPlus;
        case XKB_KEY_KP_Subtract: return kKeyKpMinus;
        case XKB_KEY_KP_0: return kKeyKp0;
        default: return s >= 0x20 && s < 0x7f ? uint32_t(s) : kKeyOther;   // Latin-1 keysyms are ASCII
    }
}

} // namespace

struct Session::Keyboard {
    wlr_keyboard* kb = nullptr;
    Listener key, modifiers, destroy;
};

Session::Session() = default;

Session::~Session() {
    if (mCompletionSource) wl_event_source_remove(mCompletionSource);
    if (mCompletion >= 0) close(mCompletion);
    mPresented.disconnect();
    mKeyboards.clear();
    for (Listener* l : { &mNewOutput, &mNewInput, &mOutputFrame, &mOutputRequestState, &mOutputDestroy, &mCursorMotion,
                         &mCursorMotionAbs, &mCursorButton, &mCursorAxis, &mCursorFrame, &mRequestCursor })
        l->disconnect();
    if (mDisplay) wl_display_destroy_clients(mDisplay);
    if (mGpu)
        for (auto& [buffer, image] : mOutputImages) mGpu->destroyImage(static_cast<EGLImageKHR>(image));
    mOutputImages.clear();
    if (mXcursor) wlr_xcursor_manager_destroy(mXcursor);
    if (mCursor) wlr_cursor_destroy(mCursor);
    if (mBackend) wlr_backend_destroy(mBackend);
    if (mDisplay) wl_display_destroy(mDisplay);
}

bool Session::start() {
    wlr_log_init(getenv("FD_DEBUG") ? WLR_DEBUG : WLR_INFO, nullptr);
    char const* q = getenv("FD_QUALITY");
    mLowQuality = q && std::strcmp(q, "low") == 0;
    mSupersample = q && std::strcmp(q, "high") == 0;
    mAdaptive = !q || !*q || std::strcmp(q, "auto") == 0;
    if (char const* s = getenv("FD_SCALE")) mScale = std::max(0.5f, float(std::atof(s)));
    // With a GPU, wlroots renders with OpenGL ES (window contents, cursors) and Filament draws
    // into its buffers. Without one (software GL in a VM), the CPU path: pixman, shared memory.
    char const* mode = getenv("FD_RENDER");
    bool software = getenv("LIBGL_ALWAYS_SOFTWARE") || (mode && std::strcmp(mode, "cpu") == 0);
    setenv("WLR_RENDERER", software ? "pixman" : "gles2", 0);

    mDisplay = wl_display_create();
    wl_event_loop* loop = wl_display_get_event_loop(mDisplay);
    mBackend = wlr_backend_autocreate(loop, &mSession);
    if (!mBackend) return false;
    mRenderer = wlr_renderer_autocreate(mBackend);
    if (!mRenderer && !software) {
        std::fprintf(stderr, "filament-desktop: no GPU renderer, rendering on the CPU\n");
        setenv("WLR_RENDERER", "pixman", 1);
        mRenderer = wlr_renderer_autocreate(mBackend);
    }
    if (!mRenderer) return false;
    mAllocator = wlr_allocator_autocreate(mBackend, mRenderer);
    if (!mAllocator) return false;
    std::string gl = glRendererOf(mRenderer);
    // Mesa's software rasterizer behind a render node (a VM without 3D): the light profile
    bool cpuGl = gl.find("llvmpipe") != std::string::npos || gl.find("softpipe") != std::string::npos;
    if (cpuGl && (!q || !*q)) mLowQuality = true;
    // A virtual GPU (virgl) may offer only OpenGL ES (on a Mac host, it is Metal underneath):
    // apps that need desktop OpenGL (Ghostty) get Mesa's software GL instead
    if (gl.find("virgl") != std::string::npos) setenv("FD_APP_SOFTWARE_GL", "1", 0);
    if (wlr_renderer_is_gles2(mRenderer) && (mAllocator->buffer_caps & WLR_BUFFER_CAP_DMABUF)) {
        char* node = drmGetRenderDeviceNameFromFd(wlr_renderer_get_drm_fd(mRenderer));
        mGpu = std::make_unique<GpuPlatform>(node ? node : "");
        std::printf("filament-desktop: rendering on the GPU (%s, %s)\n", node ? node : "default device", gl.c_str());
        free(node);
        mCompletion = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (mCompletion >= 0) {
            mCompletionSource = wl_event_loop_add_fd(loop, mCompletion, WL_EVENT_READABLE,
                [](int, uint32_t, void* data) {
                    static_cast<Session*>(data)->onGpuSubmitted();
                    return 0;
                }, this);
            if (mCompletionSource) mGpu->setCompletionFd(mCompletion);
        }
    } else {
        std::printf("filament-desktop: rendering on the CPU (no dmabuf-capable GPU renderer)\n");
    }
    wlr_presentation_create(mDisplay, mBackend, 1);
    mLayout = wlr_output_layout_create(mDisplay);
    mSeat = wlr_seat_create(mDisplay, "seat0");

    mCursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout(mCursor, mLayout);
    mXcursor = wlr_xcursor_manager_create(getenv("XCURSOR_THEME"), 24);

    mNewOutput.connect(&mBackend->events.new_output, [this](void* d) { onNewOutput(static_cast<wlr_output*>(d)); });
    mNewInput.connect(&mBackend->events.new_input, [this](void* d) { onNewInput(static_cast<wlr_input_device*>(d)); });
    mCursorMotion.connect(&mCursor->events.motion, [this](void* d) {
        auto* ev = static_cast<wlr_pointer_motion_event*>(d);
        wlr_cursor_move(mCursor, &ev->pointer->base, ev->delta_x, ev->delta_y);
        pointerMoved(ev->time_msec);
    });
    mCursorMotionAbs.connect(&mCursor->events.motion_absolute, [this](void* d) {
        auto* ev = static_cast<wlr_pointer_motion_absolute_event*>(d);
        wlr_cursor_warp_absolute(mCursor, &ev->pointer->base, ev->x, ev->y);
        pointerMoved(ev->time_msec);
    });
    mCursorButton.connect(&mCursor->events.button, [this](void* d) {
        auto* ev = static_cast<wlr_pointer_button_event*>(d);
        wlr_keyboard* kb = wlr_seat_get_keyboard(mSeat);
        uint32_t mods = kb ? shellMods(wlr_keyboard_get_modifiers(kb)) : 0;
        if (getenv("FD_INPUT_DEBUG"))
            std::printf("input: button %u %s at %.1f, %.1f\n", ev->button,
                        ev->state == WL_POINTER_BUTTON_STATE_PRESSED ? "down" : "up", mCursor->x, mCursor->y);
        if (mShellReady) mShell->pointerButton(ev->button, ev->state == WL_POINTER_BUTTON_STATE_PRESSED, mods);
    });
    mCursorAxis.connect(&mCursor->events.axis, [this](void* d) {
        auto* ev = static_cast<wlr_pointer_axis_event*>(d);
        if (!mShellReady) return;
        float v = float(ev->delta);
        if (ev->orientation == WL_POINTER_AXIS_VERTICAL_SCROLL) mShell->pointerAxis(0.0f, v);
        else mShell->pointerAxis(v, 0.0f);
    });
    mRequestCursor.connect(&mSeat->events.request_set_cursor, [this](void* d) {
        // a client inside its own surface picks the cursor
        auto* ev = static_cast<wlr_seat_pointer_request_set_cursor_event*>(d);
        if (ev->seat_client == mSeat->pointer_state.focused_client)
            wlr_cursor_set_surface(mCursor, ev->surface, ev->hotspot_x, ev->hotspot_y);
    });

    char const* socket = wl_display_add_socket_auto(mDisplay);
    if (!socket) return false;
    mSocket = socket;
    setenv("WAYLAND_DISPLAY", socket, 1);   // for the apps we launch
    unsetenv("DISPLAY");
    setenv("XDG_CURRENT_DESKTOP", "Filament", 1);
    setenv("XDG_SESSION_TYPE", "wayland", 1);
    if (getenv("DBUS_SESSION_BUS_ADDRESS") &&
        std::system("dbus-update-activation-environment --systemd WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE") != 0)
        std::fprintf(stderr, "theme: could not publish the Wayland session environment\n");

    if (!wlr_backend_start(mBackend)) return false;
    return mOutput != nullptr;
}

void Session::onNewOutput(wlr_output* output) {
    if (mOutput) return;   // one screen for now
    wlr_output_init_render(output, mAllocator, mRenderer);
    wlr_output_state st;
    wlr_output_state_init(&st);
    wlr_output_state_set_enabled(&st, true);
    if (wlr_output_mode* mode = wlr_output_preferred_mode(output)) {
        wlr_output_mode* candidate;
        wl_list_for_each(candidate, &output->modes, link) {
            if (candidate->width == mode->width && candidate->height == mode->height &&
                candidate->refresh > mode->refresh) mode = candidate;
        }
        wlr_output_state_set_mode(&st, mode);
        if (!wlr_output_test_state(output, &st)) wlr_output_state_set_mode(&st, wlr_output_preferred_mode(output));
    }
    wlr_output_commit_state(output, &st);
    wlr_output_state_finish(&st);
    mOutput = output;

    mPresented.connect(&output->events.present, [this](void* data) {
        if (!static_cast<wlr_output_event_present*>(data)->presented) return;
        if (getenv("FD_PERF")) ++mPerfPresented;
        double now = nowSeconds();
        if (!mPresentStart) {
            mPresentStart = now;
            return;
        }
        ++mPresentedCount;
        if (now - mPresentStart >= 0.5) {
            mPresentedFps = int(mPresentedCount / (now - mPresentStart) + 0.5);
            mPresentedCount = 0;
            mPresentStart = now;
        }
    });
    if (getenv("FD_PERF")) std::printf("output: %dx%d %.2f Hz\n", output->width, output->height, output->refresh / 1000.0);
    mOutputFrame.connect(&output->events.frame, [this](void*) { onFrame(); });
    mOutputRequestState.connect(&output->events.request_state, [this](void* d) {
        auto* ev = static_cast<wlr_output_event_request_state*>(d);
        wlr_output_commit_state(mOutput, ev->state);
        if (mShellReady) mShell->outputChanged();
    });
    mOutputDestroy.connect(&output->events.destroy, [this](void*) {
        mPresented.disconnect();
        mOutput = nullptr;
        wl_display_terminate(mDisplay);
    });
    wlr_output_layout_add_auto(mLayout, output);
    wlr_output_create_global(output, mDisplay);
    wlr_xcursor_manager_load(mXcursor, 1.0f);
    wlr_cursor_set_xcursor(mCursor, mXcursor, "default");
    wlr_cursor_warp(mCursor, nullptr, output->width * 0.5, output->height * 0.5);
}

void Session::onNewInput(wlr_input_device* device) {
    if (device->type == WLR_INPUT_DEVICE_KEYBOARD) {
        auto k = std::make_unique<Keyboard>();
        k->kb = wlr_keyboard_from_input_device(device);
        xkb_context* ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        xkb_rule_names names{};   // XKB_DEFAULT_LAYOUT etc. from the environment
        xkb_keymap* keymap = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
        wlr_keyboard_set_keymap(k->kb, keymap);
        xkb_keymap_unref(keymap);
        xkb_context_unref(ctx);
        wlr_keyboard_set_repeat_info(k->kb, 25, 600);
        Keyboard* kp = k.get();
        k->modifiers.connect(&k->kb->events.modifiers, [this, kp](void*) {
            wlr_seat_set_keyboard(mSeat, kp->kb);
            wlr_seat_keyboard_notify_modifiers(mSeat, &kp->kb->modifiers);
        });
        k->key.connect(&k->kb->events.key, [this, kp](void* d) {
            auto* ev = static_cast<wlr_keyboard_key_event*>(d);
            handleKey(*kp, ev->keycode, ev->state == WL_KEYBOARD_KEY_STATE_PRESSED);
        });
        k->destroy.connect(&device->events.destroy, [this, kp](void*) {
            mKeyboards.erase(std::remove_if(mKeyboards.begin(), mKeyboards.end(),
                                            [kp](auto& x) { return x.get() == kp; }),
                             mKeyboards.end());
        });
        wlr_seat_set_keyboard(mSeat, k->kb);
        mKeyboards.push_back(std::move(k));
    } else if (device->type == WLR_INPUT_DEVICE_POINTER) {
        wlr_cursor_attach_input_device(mCursor, device);
    }
    uint32_t caps = WL_SEAT_CAPABILITY_POINTER | (mKeyboards.empty() ? 0 : WL_SEAT_CAPABILITY_KEYBOARD);
    wlr_seat_set_capabilities(mSeat, caps);
}

bool Session::handleKey(Keyboard& k, uint32_t keycode, bool pressed) {
    wlr_seat_set_keyboard(mSeat, k.kb);
    uint32_t mods = wlr_keyboard_get_modifiers(k.kb);
    xkb_keycode_t xk = keycode + 8;   // evdev -> xkb
    xkb_keysym_t const* syms = nullptr;
    int n = xkb_state_key_get_syms(k.kb->xkb_state, xk, &syms);
    for (int i = 0; i < n && pressed; ++i) {
        // the session's own keys: Ctrl+Alt+F1..F12 switch virtual terminals, Ctrl+Alt+Backspace quits
        if (syms[i] >= XKB_KEY_XF86Switch_VT_1 && syms[i] <= XKB_KEY_XF86Switch_VT_12 && mSession) {
            wlr_session_change_vt(mSession, unsigned(syms[i] - XKB_KEY_XF86Switch_VT_1 + 1));
            return true;
        }
        if (syms[i] == XKB_KEY_BackSpace && (mods & WLR_MODIFIER_CTRL) && (mods & WLR_MODIFIER_ALT)) {
            wl_display_terminate(mDisplay);
            return true;
        }
    }
    if (!mShellReady) return false;
    // the shell matches shortcuts on the unshifted key (level 0)
    xkb_layout_index_t layout = xkb_state_key_get_layout(k.kb->xkb_state, xk);
    xkb_keysym_t const* base = nullptr;
    int bn = xkb_keymap_key_get_syms_by_level(k.kb->keymap, xk, layout, 0, &base);
    KeyEvent ev;
    ev.key = bn > 0 ? shellKey(base[0]) : kKeyOther;
    ev.mods = shellMods(mods);
    ev.code = keycode;
    ev.pressed = pressed;
    mShell->key(ev);
    return true;
}

void Session::pointerMoved(uint32_t) {
    if (mShellReady) mShell->pointerMotion(float(mCursor->x) / mScale, float(mCursor->y) / mScale);
}

void Session::setCursor(CursorShape shape) {
    char const* names[] = { "default", "pointer", "ew-resize", "ns-resize", "nwse-resize", "nesw-resize", "move" };
    wlr_cursor_set_xcursor(mCursor, mXcursor, names[int(shape)]);
}

int Session::battery(bool& charging) const {
    std::error_code ec;
    for (auto& supply : std::filesystem::directory_iterator("/sys/class/power_supply", ec)) {
        std::string type, status, scope;
        std::ifstream(supply.path() / "type") >> type;
        std::ifstream(supply.path() / "scope") >> scope;
        int percent;
        if (type != "Battery" || scope == "Device" || !(std::ifstream(supply.path() / "capacity") >> percent)) continue;
        std::ifstream(supply.path() / "status") >> status;
        charging = status == "Charging";
        return percent;
    }
    return -1;
}

Host::Output Session::output() const {
    int w = mOutput ? mOutput->width : 1440, h = mOutput ? mOutput->height : 900;
    return { w, h, float(w) / mScale, float(h) / mScale };
}

filament::Engine* Session::createEngine() {
    if (!mGpu) return filament::Engine::create(backend());
    Output o = output();
    mGpu->setTarget(EGL_NO_IMAGE_KHR, o.pixelW, o.pixelH);   // the frame's size, before the first frame
    return filament::Engine::Builder().backend(backend()).platform(mGpu.get()).build();
}

filament::SwapChain* Session::createSwapChain(filament::Engine& engine, uint64_t flags) {
    // headless: Filament renders off screen; with a GPU, into the output's buffers (GpuPlatform),
    // without one, each frame is read back and presented by wlroots
    mEngine = &engine;
    Output o = output();
    if (!mGpu) flags |= filament::SwapChain::CONFIG_READABLE;
    return engine.createSwapChain(uint32_t(o.pixelW), uint32_t(o.pixelH), flags);
}

void Session::frameRendered(filament::Engine& engine, filament::Renderer& renderer, int width, int height) {
    if (mClients && mOutput) mClients->sampled(mOutput);
    if (mGpu) return;   // already on its way to the screen
    mEngine = &engine;
    size_t size = size_t(width) * height * 4;
    if (mFrame.size() != size) mFrame.resize(size);
    mFrameW = width;
    mFrameH = height;
    renderer.readPixels(0, 0, uint32_t(width), uint32_t(height),
                        filament::Texture::PixelBufferDescriptor(
                            mFrame.data(), size, filament::Texture::Format::RGBA, filament::Texture::Type::UBYTE,
                            [](void*, size_t, void* user) { static_cast<Session*>(user)->mFrameReady = true; }, this));
}

std::string Session::resourceDir() const {
    if (char const* r = getenv("FD_RESOURCES")) return r;
    char exe[PATH_MAX] = {};
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    std::string dir = n > 0 ? std::string(exe, size_t(n)) : std::string(".");
    dir = dir.substr(0, dir.rfind('/'));
    return dir + "/../share/filament-desktop";
}

std::unique_ptr<Rasterizer> Session::createRasterizer() { return createLinuxRasterizer(); }

std::unique_ptr<ClientBackend> Session::createBackend(WindowManager& wm, Gfx& gfx, Rasterizer&) {
    auto c = std::make_unique<WaylandClients>(mDisplay, mRenderer, mAllocator, mGpu.get(), mSeat, wm, gfx, mApps);
    mClients = c.get();
    return c;
}

void Session::onFrame() {
    if (!mShellReady || !mOutput || mPending) return;
    double now = nowSeconds();
    float dt = mLastFrame > 0 ? float(std::clamp(now - mLastFrame, 0.0, 1.0 / 15.0)) : 1.0f / 60.0f;
    mLastFrame = now;
    if (mGpu) {
        renderGpuFrame(dt);
    } else {
        mShell->frame(dt);
        if (mEngine) {
            // wait for this frame's pixels (software GL in a VM: the frame is rendered right here)
            mEngine->flushAndWait();
            mEngine->pumpMessageQueues();
        }
        present();
        recordFrame();
    }
    if (mClients) mClients->framePresented();
    if (mShell->quitRequested()) wl_display_terminate(mDisplay);
}

void Session::present() {
    wlr_output_state st;
    wlr_output_state_init(&st);
    wlr_render_pass* pass = wlr_output_begin_render_pass(mOutput, &st, nullptr);
    if (!pass) {
        wlr_output_state_finish(&st);
        return;
    }
    wlr_texture* tex = nullptr;
    if (mFrameW > 0 && !mFrame.empty())
        tex = wlr_texture_from_pixels(mRenderer, DRM_FORMAT_XBGR8888, uint32_t(mFrameW * 4), uint32_t(mFrameW),
                                      uint32_t(mFrameH), mFrame.data());
    if (tex) {
        wlr_render_texture_options o{};
        o.texture = tex;
        o.dst_box = { 0, 0, mOutput->width, mOutput->height };
        wlr_render_pass_add_texture(pass, &o);
    } else {
        wlr_render_rect_options r{};
        r.box = { 0, 0, mOutput->width, mOutput->height };
        r.color = { 0, 0, 0, 1 };
        wlr_render_pass_add_rect(pass, &r);
    }
    wlr_output_add_software_cursors_to_render_pass(mOutput, pass, nullptr);
    wlr_render_pass_submit(pass);
    wlr_output_commit_state(mOutput, &st);
    wlr_output_state_finish(&st);
    if (tex) wlr_texture_destroy(tex);
}

void* Session::outputImage(wlr_buffer* buffer) {
    if (mImagesOf != mOutput->swapchain) {
        // a new swapchain (a new mode): its buffers are new too
        for (auto& [b, image] : mOutputImages) mGpu->destroyImage(static_cast<EGLImageKHR>(image));
        mOutputImages.clear();
        mImagesOf = mOutput->swapchain;
    }
    for (auto& [b, image] : mOutputImages)
        if (b == buffer) return image;
    wlr_dmabuf_attributes dmabuf{};
    if (!wlr_buffer_get_dmabuf(buffer, &dmabuf)) return nullptr;
    EGLImageKHR image = mGpu->importDmabuf(dmabuf);
    if (image == EGL_NO_IMAGE_KHR) return nullptr;
    mOutputImages.push_back({ buffer, image });
    return image;
}

void Session::recordFrame() {
    double now = nowSeconds();
    double busy = now - mLastFrame;
    if (mGpu && mAdaptive && !mLowQuality && mOutput && !mShell->directMode()) {
        // Include CPU preparation, the GPU and the final copy, excluding vsync idle.
        double budget = mOutput->refresh > 0 ? 1000.0 / mOutput->refresh : 1.0 / 60;
        // Tolerate occasional outliers. Require more headroom and a longer
        // stable period before restoring effects to avoid oscillation.
        mOver = std::clamp(mOver + (busy > budget * 0.92 ? 1 : -2), 0, 12);
        mUnder = std::clamp(mUnder + (busy < budget * 0.55 ? 1 : -4), 0, 120);
        if ((mOver == 12 && mLevel < 3) || (mUnder == 120 && mLevel > 0)) {
            mLevel += mOver == 12 ? 1 : -1;
            mOver = mUnder = 0;
            mShell->setQualityLevel(mLevel);
        }
    }
    if (!getenv("FD_PERF")) return;
    if (!mPerfStart) mPerfStart = mLastFrame;
    ++mPerfFrames;
    mPerfBusy += busy;
    if (now - mPerfStart >= 5.0) {
        std::printf("session: %.1f presented fps, %.2f ms/frame to submit (%s)\n",
                    mPerfPresented / (now - mPerfStart), mPerfBusy * 1000.0 / mPerfFrames, mGpu ? "GPU" : "CPU");
        mPerfStart = now;
        mPerfFrames = mPerfPresented = 0;
        mPerfBusy = 0;
    }
}

void Session::renderGpuFrame(float dt) {
    wlr_output_state st;
    wlr_output_state_init(&st);
    if (wlr_output_configure_primary_swapchain(mOutput, &st, &mOutput->swapchain))
        mPending = wlr_swapchain_acquire(mOutput->swapchain);
    wlr_output_state_finish(&st);
    void* image = mPending ? outputImage(mPending) : nullptr;
    if (!image) {
        if (mPending) wlr_buffer_unlock(mPending);
        mPending = nullptr;
        wlr_output_schedule_frame(mOutput);
        return;
    }
    mGpu->setTarget(static_cast<EGLImageKHR>(image), mOutput->width, mOutput->height);
    bool rendered = mShell->frame(dt);
    if (rendered && mCompletionSource) {
        mEngine->flush();
        return; // commit() wakes the Wayland loop, keeping input responsive
    }
    if (rendered) mEngine->flushAndWait();
    finishGpuFrame();
}

void Session::onGpuSubmitted() {
    eventfd_t count;
    if (eventfd_read(mCompletion, &count) != 0) return;
    mFence = mGpu->takeFence();
    if (mFence >= 0) {
        mFenceSource = wl_event_loop_add_fd(wl_display_get_event_loop(mDisplay), mFence, WL_EVENT_READABLE,
            [](int, uint32_t, void* data) {
                static_cast<Session*>(data)->finishGpuFrame();
                return 0;
            }, this);
        if (mFenceSource) return;
    }
    finishGpuFrame();
}

void Session::finishGpuFrame() {
    if (mFenceSource) wl_event_source_remove(mFenceSource);
    mFenceSource = nullptr;
    if (mFence >= 0) waitGpuFence(mFence);
    mFence = -1;
    mEngine->pumpMessageQueues();
    bool committed = false;
    if (mShellReady && mOutput && mGpu->targetWritten() && mImagesOf == mOutput->swapchain &&
        mPending->width == mOutput->width && mPending->height == mOutput->height) {
        if (wlr_render_pass* pass = wlr_renderer_begin_buffer_pass(mRenderer, mPending, nullptr)) {
            wlr_output_add_software_cursors_to_render_pass(mOutput, pass, nullptr);
            wlr_render_pass_submit(pass);
        }
        wlr_output_state st;
        wlr_output_state_init(&st);
        wlr_output_state_set_buffer(&st, mPending);
        committed = wlr_output_commit_state(mOutput, &st);
        wlr_output_state_finish(&st);
    }
    wlr_buffer_unlock(mPending);
    mPending = nullptr;
    if (committed) recordFrame();
    else if (mShellReady && mOutput) wlr_output_schedule_frame(mOutput);
}

void Session::run(Shell& shell) {
    mShell = &shell;
    mShellReady = true;
    if (mOutput) wlr_output_schedule_frame(mOutput);
    wl_display_run(mDisplay);
    mShellReady = false;
    if (mPending) {
        mEngine->flushAndWait();
        if (mFence < 0) mFence = mGpu->takeFence();
        finishGpuFrame();
    }
}

} // namespace fd
