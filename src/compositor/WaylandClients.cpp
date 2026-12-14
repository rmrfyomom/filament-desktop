#include "WaylandClients.h"

#include "GpuPlatform.h"
#include "GpuSync.h"
#include "Wlr.h"
#include "scene/Gfx.h"
#include "wm/WindowManager.h"

#include <filament/Engine.h>
#include <filament/Texture.h>

#include <gio/gio.h>
#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <unistd.h>

namespace fd {
namespace {

uint32_t nowMs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint32_t(int64_t(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000);
}

// The window's visible box in its main surface's coordinates (client-side shadows excluded).
wlr_box geometryOf(wlr_xdg_toplevel* xdg) {
    wlr_box g = xdg->base->geometry;
    if (g.width <= 0 || g.height <= 0) {
        wlr_surface* s = xdg->base->surface;
        g = { 0, 0, s->current.width, s->current.height };
    }
    return g;
}

// wlr_edges (TOP 1, BOTTOM 2, LEFT 4, RIGHT 8) -> the shell's WindowLayer edge bits
// (Left 1, Right 2, Top 4, Bottom 8)
int shellEdges(uint32_t e) {
    return (e & WLR_EDGE_LEFT ? 1 : 0) | (e & WLR_EDGE_RIGHT ? 2 : 0) | (e & WLR_EDGE_TOP ? 4 : 0) |
           (e & WLR_EDGE_BOTTOM ? 8 : 0);
}

} // namespace

struct WaylandClients::Toplevel {
    wlr_xdg_toplevel* xdg = nullptr;
    WindowId id = kNoWindow;
    bool mapped = false, dead = false;
    std::string dockId;
    Listener map, unmap, commit, destroy, reqMaximize, reqFullscreen, reqMinimize, reqMove, reqResize, setTitle;
    wlr_xdg_toplevel_decoration_v1* decoration = nullptr;
    Listener decoMode, decoDestroy;
    filament::Texture* tex = nullptr;
    int texW = 0, texH = 0;
    wlr_buffer* buffer = nullptr;          // GPU path: the composited window, and its EGL image
    EGLImageKHR image = EGL_NO_IMAGE_KHR;
    uint64_t signature = 0;
    int reportedW = 0, reportedH = 0;

    void disconnectAll() {
        for (Listener* l : { &map, &unmap, &commit, &destroy, &reqMaximize, &reqFullscreen, &reqMinimize, &reqMove,
                             &reqResize, &setTitle, &decoMode, &decoDestroy })
            l->disconnect();
    }
};

struct WaylandClients::Popup {
    wlr_xdg_popup* popup = nullptr;
    bool dead = false;
    Listener commit, destroy;
};

WaylandClients::WaylandClients(wl_display* display, wlr_renderer* renderer, wlr_allocator* allocator,
                               GpuPlatform* gpu, wlr_seat* seat, WindowManager& wm, Gfx& gfx, std::vector<AppInfo> apps)
    : mRenderer(renderer), mAllocator(allocator), mGpu(gpu), mSeat(seat), mWm(wm), mGfx(gfx), mApps(std::move(apps)) {
    // Buffers. With a GPU: shared memory and dmabufs (linux-dmabuf), so clients render on the
    // GPU and hand their buffers over without a copy. Without one: shared memory only, whose
    // pixels the CPU compositing reads.
    if (mGpu) wlr_renderer_init_wl_display(renderer, display);
    else wlr_renderer_init_wl_shm(renderer, display);
    wlr_compositor_create(display, 6, renderer);
    wlr_subcompositor_create(display);
    wlr_data_device_manager_create(display);
    wlr_primary_selection_v1_device_manager_create(display);

    mXdgShell = wlr_xdg_shell_create(display, 6);
    mNewToplevel.connect(&mXdgShell->events.new_toplevel,
                         [this](void* d) { onNewToplevel(static_cast<wlr_xdg_toplevel*>(d)); });
    mNewPopup.connect(&mXdgShell->events.new_popup, [this](void* d) { onNewPopup(static_cast<wlr_xdg_popup*>(d)); });

    // Prefer server decoration unless the client explicitly asks to draw its own.
    auto* kde = wlr_server_decoration_manager_create(display);
    wlr_server_decoration_manager_set_default_mode(kde, WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);
    auto* deco = wlr_xdg_decoration_manager_v1_create(display);
    mNewDecoration.connect(&deco->events.new_toplevel_decoration, [this](void* d) {
        auto* dec = static_cast<wlr_xdg_toplevel_decoration_v1*>(d);
        for (auto& t : mToplevels) {
            if (t->xdg != dec->toplevel || t->dead) continue;
            t->decoration = dec;
            Toplevel* tp = t.get();
            t->decoMode.connect(&dec->events.request_mode, [this, tp](void*) { applyDecoration(*tp); });
            t->decoDestroy.connect(&dec->events.destroy, [tp](void*) {
                tp->decoration = nullptr;
                tp->decoMode.disconnect();
                tp->decoDestroy.disconnect();
            });
            applyDecoration(*t);
        }
    });

    // clipboard and primary selection: whoever asks gets it (focus checks are wlroots')
    mSetSelection.connect(&seat->events.request_set_selection, [this](void* d) {
        auto* ev = static_cast<wlr_seat_request_set_selection_event*>(d);
        wlr_seat_set_selection(mSeat, ev->source, ev->serial);
    });
    mSetPrimary.connect(&seat->events.request_set_primary_selection, [this](void* d) {
        auto* ev = static_cast<wlr_seat_request_set_primary_selection_event*>(d);
        wlr_seat_set_primary_selection(mSeat, ev->source, ev->serial);
    });
    std::signal(SIGCHLD, SIG_IGN);   // launched apps are reaped automatically
}

WaylandClients::~WaylandClients() {
    for (auto& t : mToplevels) {
        t->disconnectAll();
        retireContent(*t);
    }
    for (auto& p : mPopups) {
        p->commit.disconnect();
        p->destroy.disconnect();
    }
    for (Retired& r : mRetired) {
        if (r.tex) mGfx.engine().destroy(r.tex);
        if (r.image && mGpu) mGpu->destroyImage(static_cast<EGLImageKHR>(r.image));
        if (r.buffer) wlr_buffer_drop(r.buffer);
    }
}

void WaylandClients::retireContent(Toplevel& t) {
    // the shell may still draw it for a while (a closing window animates away with it)
    if (t.tex || t.buffer) mRetired.push_back({ t.tex, t.buffer, t.image, 120 });
    t.tex = nullptr;
    t.buffer = nullptr;
    t.image = EGL_NO_IMAGE_KHR;
    t.texW = t.texH = 0;
}

// ---- toplevels ------------------------------------------------------------------------------

void WaylandClients::onNewToplevel(wlr_xdg_toplevel* xdg) {
    auto t = std::make_unique<Toplevel>();
    t->xdg = xdg;
    Toplevel* tp = t.get();
    wlr_surface* surface = xdg->base->surface;

    t->commit.connect(&surface->events.commit, [this, tp](void*) {
        if (tp->decoration && tp->id) {
            auto* window = mWm.find(tp->id);
            auto mode = tp->decoration->current.mode;
            bool client = mode == WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
            if (window && mode && client != window->clientDecorated) {
                window->clientDecorated = client;
                configure(tp->id, window->rect.w, window->rect.h - (client || window->fullscreen ? 0 : mShell.titleHeight));
            }
        }
        if (tp->xdg->base->initial_commit) {
            // first configure: let the client pick its size; the shell places it on map
            wlr_xdg_toplevel_set_size(tp->xdg, 0, 0);
            applyDecoration(*tp);
        }
    });
    t->map.connect(&surface->events.map, [this, tp](void*) { onMap(*tp); });
    t->unmap.connect(&surface->events.unmap, [this, tp](void*) { onUnmap(*tp); });
    t->destroy.connect(&xdg->events.destroy, [this, tp](void*) {
        if (tp->mapped) onUnmap(*tp);
        tp->disconnectAll();
        tp->dead = true;   // removed in dispatch(), not inside its own callback
    });
    t->setTitle.connect(&xdg->events.set_title, [this, tp](void*) {
        if (tp->id) mWm.setTitle(tp->id, tp->xdg->title ? tp->xdg->title : "");
    });
    t->reqFullscreen.connect(&xdg->events.request_fullscreen, [this, tp](void*) {
        if (tp->id) mWm.setFullscreen(tp->id, tp->xdg->requested.fullscreen);
        // a configure is owed even when nothing changes
        if (tp->xdg->base->initialized) wlr_xdg_surface_schedule_configure(tp->xdg->base);
    });
    t->reqMaximize.connect(&xdg->events.request_maximize, [this, tp](void*) {
        Window const* w = tp->id ? mWm.find(tp->id) : nullptr;
        if (w && w->maximized != tp->xdg->requested.maximized) mWm.toggleMaximized(tp->id);
        if (tp->xdg->base->initialized) wlr_xdg_surface_schedule_configure(tp->xdg->base);
    });
    t->reqMinimize.connect(&xdg->events.request_minimize, [this, tp](void*) {
        if (tp->id) mWm.setMinimized(tp->id, true);
    });
    t->reqMove.connect(&xdg->events.request_move, [this, tp](void*) {
        if (tp->id && mShell.beginMove) mShell.beginMove(tp->id);
    });
    t->reqResize.connect(&xdg->events.request_resize, [this, tp](void* d) {
        auto* ev = static_cast<wlr_xdg_toplevel_resize_event*>(d);
        if (tp->id && mShell.beginResize) mShell.beginResize(tp->id, shellEdges(ev->edges));
    });
    mToplevels.push_back(std::move(t));
}

void WaylandClients::applyDecoration(Toplevel& t) {
    if (t.decoration && t.xdg->base->initialized)
        wlr_xdg_toplevel_decoration_v1_set_mode(t.decoration,
            t.decoration->requested_mode == WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                ? WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                : WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

std::string WaylandClients::dockIdFor(std::string const& waylandAppId) const {
    for (AppInfo const& a : mApps)
        if (!waylandAppId.empty() && (a.waylandAppId == waylandAppId || a.id == waylandAppId)) return a.id;
    return waylandAppId.empty() ? "app" : waylandAppId;
}

void WaylandClients::onMap(Toplevel& t) {
    t.mapped = true;
    std::string appId = t.xdg->app_id ? t.xdg->app_id : "";
    t.dockId = dockIdFor(appId);
    // unknown app id: probably the app the dock just launched
    bool known = std::any_of(mApps.begin(), mApps.end(), [&](AppInfo const& a) { return a.id == t.dockId; });
    if (!known && !mPendingLaunches.empty()) t.dockId = mPendingLaunches.front();
    auto pending = std::find(mPendingLaunches.begin(), mPendingLaunches.end(), t.dockId);
    if (pending != mPendingLaunches.end()) mPendingLaunches.erase(pending);

    wlr_box g = geometryOf(t.xdg);
    std::string title = t.xdg->title ? t.xdg->title : t.dockId;
    bool client = t.decoration ? t.decoration->current.mode == WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                               : (appId == "google-chrome" || appId == "chromium" || appId == "google-chrome-stable");
    float bar = client ? 0.0f : mShell.titleHeight;
    WindowId id = mWm.addWindow(t.dockId, title, float(g.width), float(g.height) + bar);
    mWm.find(id)->clientDecorated = client;
    t.id = id;
    // addWindow activated the new id before find() could resolve it.
    if (mWm.focused() == id) setActivated(id, true);
    t.reportedW = g.width;
    t.reportedH = g.height;
    // the window manager may have placed it smaller than it asked for (work area): tell it
    if (Window const* w = mWm.find(id)) configure(id, w->rect.w, w->rect.h - bar);
    if (t.xdg->requested.fullscreen) mWm.setFullscreen(id, true);
    else if (t.xdg->requested.maximized) mWm.toggleMaximized(id);
    t.signature = 0;   // composite on the next dispatch
}

void WaylandClients::onUnmap(Toplevel& t) {
    t.mapped = false;
    if (t.id) mWm.removeWindow(t.id);   // the shell animates it away with its last picture
    t.id = kNoWindow;
    retireContent(t);
}

WaylandClients::Toplevel* WaylandClients::find(WindowId id) {
    if (!id) return nullptr;
    for (auto& t : mToplevels)
        if (t->id == id && !t->dead) return t.get();
    return nullptr;
}

// ---- popups ---------------------------------------------------------------------------------

void WaylandClients::onNewPopup(wlr_xdg_popup* popup) {
    auto p = std::make_unique<Popup>();
    p->popup = popup;
    Popup* pp = p.get();
    p->commit.connect(&popup->base->surface->events.commit, [pp](void*) {
        if (!pp->popup->base->initial_commit) return;
        // keep menus inside their window: the box is the root toplevel's window geometry
        wlr_surface* parent = pp->popup->parent;
        wlr_xdg_toplevel* root = nullptr;
        while (parent && !root) {
            if ((root = wlr_xdg_toplevel_try_from_wlr_surface(parent))) break;
            wlr_xdg_surface* xs = wlr_xdg_surface_try_from_wlr_surface(parent);
            parent = xs && xs->role == WLR_XDG_SURFACE_ROLE_POPUP ? xs->popup->parent : nullptr;
        }
        if (root) {
            wlr_box box = geometryOf(root);
            wlr_xdg_popup_unconstrain_from_box(pp->popup, &box);
        }
        wlr_xdg_surface_schedule_configure(pp->popup->base);
    });
    p->destroy.connect(&popup->events.destroy, [pp](void*) {
        pp->commit.disconnect();
        pp->destroy.disconnect();
        pp->dead = true;
    });
    mPopups.push_back(std::move(p));
}

// ---- shell -> clients -------------------------------------------------------------------------

void WaylandClients::configure(WindowId id, float w, float h) {
    Toplevel* t = find(id);
    if (!t) return;
    Window const* win = mWm.find(id);
    wlr_xdg_toplevel_set_size(t->xdg, int(std::lround(w)), int(std::lround(h)));
    if (win) {
        wlr_xdg_toplevel_set_fullscreen(t->xdg, win->fullscreen);
        wlr_xdg_toplevel_set_maximized(t->xdg, win->maximized);
    }
}

void WaylandClients::setActivated(WindowId id, bool active) {
    Toplevel* t = find(id);
    if (!t) return;
    wlr_xdg_toplevel_set_activated(t->xdg, active);
    wlr_surface* s = t->xdg->base->surface;
    if (active) {
        wlr_keyboard* kb = wlr_seat_get_keyboard(mSeat);
        wlr_seat_keyboard_notify_enter(mSeat, s, kb ? kb->keycodes : nullptr, kb ? kb->num_keycodes : 0,
                                       kb ? &kb->modifiers : nullptr);
    } else if (mSeat->keyboard_state.focused_surface == s) {
        wlr_seat_keyboard_notify_clear_focus(mSeat);
    }
}

void WaylandClients::requestClose(WindowId id) {
    if (Toplevel* t = find(id)) wlr_xdg_toplevel_send_close(t->xdg);
}

void WaylandClients::pointerMotion(WindowId id, float x, float y) {
    Toplevel* t = find(id);
    if (!t) return;
    wlr_box g = geometryOf(t->xdg);
    double px = x + g.x, py = y + g.y;   // in the toplevel surface's coordinates
    double sx = 0, sy = 0;
    wlr_surface* s = wlr_xdg_surface_surface_at(t->xdg->base, px, py, &sx, &sy);
    wlr_surface* focused = mSeat->pointer_state.focused_surface;
    if ((!s || mSeat->pointer_state.button_count > 0) && focused) {
        // outside every surface, or dragging: keep feeding the focused surface, in its coordinates
        struct Find { wlr_surface* target; double ox, oy; bool found; } f{ focused, 0, 0, false };
        wlr_xdg_surface_for_each_surface(
            t->xdg->base,
            [](wlr_surface* surf, int ox, int oy, void* data) {
                auto* f = static_cast<Find*>(data);
                if (surf == f->target) { f->ox = ox; f->oy = oy; f->found = true; }
            },
            &f);
        if (f.found) {
            s = focused;
            sx = px - f.ox;
            sy = py - f.oy;
        }
    }
    if (!s) return;
    if (s != focused) wlr_seat_pointer_notify_enter(mSeat, s, sx, sy);
    else wlr_seat_pointer_notify_motion(mSeat, nowMs(), sx, sy);
    wlr_seat_pointer_notify_frame(mSeat);
}

void WaylandClients::pointerButton(WindowId id, uint32_t button, bool pressed) {
    wlr_seat_pointer_notify_button(mSeat, nowMs(), button,
                                   pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    wlr_seat_pointer_notify_frame(mSeat);
}

void WaylandClients::pointerAxis(WindowId id, float dx, float dy) {
    // libinput wheel deltas are 15 per notch; wl_pointer's high-resolution steps are 120
    uint32_t ms = nowMs();
    if (dy != 0.0f)
        wlr_seat_pointer_notify_axis(mSeat, ms, WL_POINTER_AXIS_VERTICAL_SCROLL, dy, int32_t(dy / 15.0f * 120.0f),
                                     WL_POINTER_AXIS_SOURCE_WHEEL, WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
    if (dx != 0.0f)
        wlr_seat_pointer_notify_axis(mSeat, ms, WL_POINTER_AXIS_HORIZONTAL_SCROLL, dx, int32_t(dx / 15.0f * 120.0f),
                                     WL_POINTER_AXIS_SOURCE_WHEEL, WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
    wlr_seat_pointer_notify_frame(mSeat);
}

void WaylandClients::pointerLeave(WindowId id) {
    wlr_seat_pointer_notify_clear_focus(mSeat);
}

void WaylandClients::key(WindowId id, uint32_t keycode, bool pressed) {
    Toplevel* t = find(id);
    if (!t) return;
    if (mSeat->keyboard_state.focused_surface != t->xdg->base->surface) setActivated(id, true);
    wlr_seat_keyboard_notify_key(mSeat, nowMs(), keycode,
                                 pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
}

void WaylandClients::setPreferDark(bool dark) {
    // The GTK Settings portal watches this key and publishes Appearance.color-scheme.
    auto* source = g_settings_schema_source_get_default();
    auto* schema = source ? g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", true) : nullptr;
    if (!schema) {
        std::fprintf(stderr, "theme: install gsettings-desktop-schemas to propagate the colour scheme\n");
        return;
    }
    GSettings* settings = g_settings_new_full(schema, nullptr, nullptr);
    if (!g_settings_set_string(settings, "color-scheme", dark ? "prefer-dark" : "prefer-light"))
        std::fprintf(stderr, "theme: failed to change color-scheme\n");
    g_settings_sync();
    g_object_unref(settings);
    g_settings_schema_unref(schema);
}

void WaylandClients::launch(AppInfo const& app) {
    if (app.exec.empty()) return;
    mPendingLaunches.push_back(app.id);
    if (mPendingLaunches.size() > 8) mPendingLaunches.erase(mPendingLaunches.begin());
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        unsetenv("EGL_PLATFORM");   // ours (headless rendering), not the client's
        unsetenv("mesa_glthread");
        if (getenv("FD_APP_SOFTWARE_GL")) setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
        execl("/bin/sh", "/bin/sh", "-c", app.exec.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
}

filament::Texture* WaylandClients::contentTexture(WindowId id) {
    Toplevel* t = find(id);
    return t ? t->tex : nullptr;
}

// ---- frames -----------------------------------------------------------------------------------

void WaylandClients::dispatch() {
    // forget destroyed objects (outside their own callbacks)
    mToplevels.erase(std::remove_if(mToplevels.begin(), mToplevels.end(),
                                    [this](auto& t) {
                                        if (t->dead) retireContent(*t);
                                        return t->dead;
                                    }),
                     mToplevels.end());
    mPopups.erase(std::remove_if(mPopups.begin(), mPopups.end(), [](auto& p) { return p->dead; }), mPopups.end());
    for (size_t i = 0; i < mRetired.size();) {
        Retired& r = mRetired[i];
        if (--r.frames <= 0) {
            if (r.tex) mGfx.engine().destroy(r.tex);
            if (r.image && mGpu) mGpu->destroyImage(static_cast<EGLImageKHR>(r.image));
            if (r.buffer) wlr_buffer_drop(r.buffer);
            mRetired.erase(mRetired.begin() + long(i));
        } else {
            ++i;
        }
    }
    // redraw the windows whose surfaces committed something
    for (auto& t : mToplevels) {
        if (!t->mapped || t->dead) continue;
        struct Sig { uint64_t h; } sig{ 1469598103934665603ull };
        wlr_xdg_surface_for_each_surface(
            t->xdg->base,
            [](wlr_surface* s, int x, int y, void* data) {
                auto* g = static_cast<Sig*>(data);
                for (uint64_t v : { uint64_t(reinterpret_cast<uintptr_t>(s)), uint64_t(s->current.seq), uint64_t(uint32_t(x)),
                                    uint64_t(uint32_t(y)) })
                    g->h = (g->h ^ v) * 1099511628211ull;
            },
            &sig);
        wlr_box g = geometryOf(t->xdg);
        sig.h = (sig.h ^ uint64_t(uint32_t(g.x) | uint64_t(uint32_t(g.y)) << 32)) * 1099511628211ull;
        if (sig.h != t->signature) {
            t->signature = sig.h;
            composite(*t);
        }
    }
    finishGpuWork();
}

void WaylandClients::composite(Toplevel& t) {
    wlr_box g = geometryOf(t.xdg);
    if (g.width <= 0 || g.height <= 0) return;
    int scale = std::max(1, int(t.xdg->base->surface->current.scale));
    int W = g.width * scale, H = g.height * scale;
    if (!(mGpu ? compositeGpu(t, W, H, scale) : compositeCpu(t, W, H, scale))) return;

    // the client settled on a size of its own: the shell adopts it (no new configure)
    if ((g.width != t.reportedW || g.height != t.reportedH) && t.id && mShell.surfaceSize) {
        t.reportedW = g.width;
        t.reportedH = g.height;
        mShell.surfaceSize(t.id, float(g.width), float(g.height));
    }
}

bool WaylandClients::compositeCpu(Toplevel& t, int W, int H, int scale) {
    Bitmap out;
    out.width = W;
    out.height = H;
    out.pixels.assign(size_t(W) * H * 4, 0);
    pixman_image_t* dst = pixman_image_create_bits(PIXMAN_a8b8g8r8, W, H, reinterpret_cast<uint32_t*>(out.pixels.data()), W * 4);

    // the toplevel, then its subsurfaces and popups in stacking order, blended over each other
    struct Ctx { pixman_image_t* dst; wlr_box g; int scale; } ctx{ dst, geometryOf(t.xdg), scale };
    wlr_xdg_surface_for_each_surface(
        t.xdg->base,
        [](wlr_surface* s, int sx, int sy, void* data) {
            auto* c = static_cast<Ctx*>(data);
            wlr_texture* tex = wlr_surface_get_texture(s);
            if (!tex) return;
            int tw = int(tex->width), th = int(tex->height);
            std::vector<uint8_t> px(size_t(tw) * th * 4);
            wlr_texture_read_pixels_options opt{ px.data(), DRM_FORMAT_ABGR8888, uint32_t(tw * 4), 0, 0, {} };
            if (!wlr_texture_read_pixels(tex, &opt)) return;
            pixman_image_t* src = pixman_image_create_bits(PIXMAN_a8b8g8r8, tw, th, reinterpret_cast<uint32_t*>(px.data()), tw * 4);
            pixman_image_composite32(PIXMAN_OP_OVER, src, nullptr, c->dst, 0, 0, 0, 0, (sx - c->g.x) * c->scale,
                                     (sy - c->g.y) * c->scale, tw, th);
            pixman_image_unref(src);
        },
        &ctx);
    pixman_image_unref(dst);

    // a new size needs a new texture; the old one may still be drawn this frame
    if (t.tex && (W != t.texW || H != t.texH)) retireContent(t);
    mGfx.updateTexture(t.tex, out, false);
    t.texW = W;
    t.texH = H;
    return true;
}

bool WaylandClients::compositeGpu(Toplevel& t, int W, int H, int scale) {
    using namespace filament;
    if (t.buffer && (W != t.texW || H != t.texH)) retireContent(t);
    if (!t.buffer) {
        // the driver picks the layout (no explicit modifier): wlroots renders into it, Filament
        // samples it, both on the same GPU
        wlr_drm_format_set formats{};
        wlr_drm_format_set_add(&formats, DRM_FORMAT_ARGB8888, DRM_FORMAT_MOD_INVALID);
        t.buffer = wlr_allocator_create_buffer(mAllocator, W, H, wlr_drm_format_set_get(&formats, DRM_FORMAT_ARGB8888));
        wlr_drm_format_set_finish(&formats);
        wlr_dmabuf_attributes dmabuf{};
        if (!t.buffer || !wlr_buffer_get_dmabuf(t.buffer, &dmabuf)) {
            std::fprintf(stderr, "filament-desktop: no GPU buffer for a %dx%d window\n", W, H);
            retireContent(t);
            return false;
        }
        t.image = mGpu->importDmabuf(dmabuf);
        if (t.image == EGL_NO_IMAGE_KHR) {
            retireContent(t);
            return false;
        }
        t.tex = Texture::Builder()
                    .width(uint32_t(W))
                    .height(uint32_t(H))
                    .levels(1)
                    .format(Texture::InternalFormat::RGBA8)
                    .sampler(Texture::Sampler::SAMPLER_2D)
                    .external()
                    .build(mGfx.engine());
        t.tex->setExternalImage(mGfx.engine(), mGpu->createExternalImage(t.image));
        t.texW = W;
        t.texH = H;
    }

    // the toplevel, then its subsurfaces and popups in stacking order, over transparency
    wlr_render_pass* pass = wlr_renderer_begin_buffer_pass(mRenderer, t.buffer, nullptr);
    if (!pass) return false;
    wlr_render_rect_options clear{};
    clear.box = { 0, 0, W, H };
    clear.color = { 0, 0, 0, 0 };
    clear.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
    wlr_render_pass_add_rect(pass, &clear);
    struct Ctx { wlr_render_pass* pass; wlr_box g; int scale; } ctx{ pass, geometryOf(t.xdg), scale };
    wlr_xdg_surface_for_each_surface(
        t.xdg->base,
        [](wlr_surface* s, int sx, int sy, void* data) {
            auto* c = static_cast<Ctx*>(data);
            wlr_texture* tex = wlr_surface_get_texture(s);
            if (!tex) return;
            wlr_render_texture_options o{};
            o.texture = tex;
            o.dst_box = { (sx - c->g.x) * c->scale, (sy - c->g.y) * c->scale, s->current.width * c->scale,
                          s->current.height * c->scale };
            o.transform = s->current.transform;
            wlr_render_pass_add_texture(c->pass, &o);
        },
        &ctx);
    wlr_render_pass_submit(pass);
    mGpuPending = true;
    return true;
}

void WaylandClients::finishGpuWork() {
    // wlroots composited on its own GL context: let it finish before Filament samples the
    // buffers on another (implicit synchronisation across contexts is not a given)
    if (!mGpuPending) return;
    mGpuPending = false;
    wlr_egl* egl = wlr_gles2_renderer_get_egl(mRenderer);
    EGLDisplay prevDisplay = eglGetCurrentDisplay();
    EGLContext prevContext = eglGetCurrentContext();
    EGLSurface prevDraw = eglGetCurrentSurface(EGL_DRAW), prevRead = eglGetCurrentSurface(EGL_READ);
    if (!eglMakeCurrent(wlr_egl_get_display(egl), EGL_NO_SURFACE, EGL_NO_SURFACE, wlr_egl_get_context(egl))) return;
    static auto finish = reinterpret_cast<void (*)()>(eglGetProcAddress("glFinish"));
    int fence = exportGpuFence();
    if (fence >= 0) mGpu->setClientFence(fence);
    else if (finish) finish();
    if (prevDisplay != EGL_NO_DISPLAY) eglMakeCurrent(prevDisplay, prevDraw, prevRead, prevContext);
    else eglMakeCurrent(wlr_egl_get_display(egl), EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

// Sample the committed state before returning to the event loop. Clients can
// commit their next buffer while our output fence is still pending.
void WaylandClients::sampled(wlr_output* output) {
    auto* top = mWm.find(mWm.topmostOn(mWm.workspace()));
    for (auto& t : mToplevels) {
        if (t->dead || !t->mapped || !t->tex) continue;
        auto* w = mWm.find(t->id);
        if (!w || w->minimized || w->workspace != mWm.workspace() || (top && top->fullscreen && top != w)) continue;
        wlr_xdg_surface_for_each_surface(t->xdg->base, [](wlr_surface* s, int, int, void* data) {
            auto* out = static_cast<wlr_output*>(data);
            wlr_surface_send_enter(s, out);
            wlr_presentation_surface_textured_on_output(s, out);
        }, output);
    }
}

void WaylandClients::framePresented() {
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    for (auto& t : mToplevels) {
        if (t->dead) continue;
        wlr_xdg_surface_for_each_surface(
            t->xdg->base, [](wlr_surface* s, int, int, void* d) { wlr_surface_send_frame_done(s, static_cast<timespec*>(d)); },
            &now);
    }
}

} // namespace fd
