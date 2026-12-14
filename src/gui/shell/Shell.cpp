#include "shell/Shell.h"


#include <filament/Camera.h>
#include <filament/ColorGrading.h>
#include <filament/Engine.h>
#include <filament/IndirectLight.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/SwapChain.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <utils/EntityManager.h>

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

using namespace filament;

namespace fd {

// PBR Neutral keeps UI colours faithful; the scene's light levels are tuned for exposure ~1
// (kExposure, Theme.h).

bool Shell::init(Host& host, ShellOptions const& options) {
    mHost = &host;
    mOptions = options;

    mEngine = host.createEngine();
    if (!mEngine) return false;
    uint64_t flags = options.screenshotPath.empty() ? 0 : SwapChain::CONFIG_READABLE;
    mSwapChain = host.createSwapChain(*mEngine, flags);
    if (!mSwapChain) return false;
    mRenderer = mEngine->createRenderer();
    mScene = mEngine->createScene();
    mView = mEngine->createView();
    mCameraEntity = utils::EntityManager::get().create();
    mCamera = mEngine->createCamera(mCameraEntity);
    mView->setScene(mScene);
    mView->setCamera(mCamera);

    std::string resources = host.resourceDir();
    mRaster = host.createRasterizer();
    mGfx = std::make_unique<Gfx>(*mEngine, *mScene, resources, *mRaster);
    mOverlayScene = mEngine->createScene();
    mOverlayView = mEngine->createView();
    mOverlayView->setScene(mOverlayScene);
    mOverlayView->setCamera(mCamera);
    mOverlayView->setPostProcessingEnabled(false);
    mOverlayView->setShadowingEnabled(false);
    mOverlayView->setBlendMode(View::BlendMode::TRANSLUCENT);
    mGfx->setOverlayScene(mOverlayScene);

    mSettings.load();
    if (getenv("FD_DARK")) mSettings.theme = "Dark";
    mUiScale.snap(mSettings.scale * 0.1f);
    if (mSettings.dark()) mTheme = Theme::dark();
    setupView();
    setQualityLevel(host.lowQuality() ? 3 : 0);
    resize();

    mBackend = host.createBackend(mWm, *mGfx, *mRaster);
    ClientBackend::ShellLink link;
    link.titleHeight = WindowLayer::kTitleH;
    link.surfaceSize = [this](WindowId id, float w, float h) {
        Window const* win = mWm.find(id);
        float title = win && (win->fullscreen || win->clientDecorated) ? 0.0f : WindowLayer::kTitleH;
        mWm.adoptSize(id, w, h + title);
    };
    link.beginMove = [this](WindowId id) {
        Window const* w = mWm.find(id);
        if (!w || w->fullscreen || mDrag != Drag::None) return;
        mDrag = Drag::Move;
        mDragWindow = id;
        mMoveStart = w->rect;
        mGrabX = mPointerX - w->rect.x;
        mGrabY = mPointerY - w->rect.y;
        mPointerGrab = kNoWindow;   // the shell drives the pointer now
        mWindows.setInteractive(id);
    };
    link.beginResize = [this](WindowId id, int edges) {
        Window const* w = mWm.find(id);
        if (!w || w->fullscreen || mDrag != Drag::None) return;
        mDrag = Drag::Resize;
        mDragWindow = id;
        mResizeEdges = edges;
        mResizeStart = w->rect;
        mGrabX = mPointerX;
        mGrabY = mPointerY;
        mPointerGrab = kNoWindow;
        mWindows.setInteractive(id);
    };
    mBackend->setShellLink(link);
    mBackend->setPreferDark(mTheme.kind == Theme::Kind::Dark);
    mWm.setHooks({
        // clients get the content area: the title bar is drawn by us (server-side decoration)
        .configure = [this](WindowId id, float w, float h) {
            Window const* win = mWm.find(id);
            if (win && win->appId == "settings") return;
            float title = win && (win->fullscreen || win->clientDecorated) ? 0.0f : WindowLayer::kTitleH;   // fullscreen: no decorations
            mBackend->configure(id, w, std::max(h - title, 1.0f));
        },
        .activated = [this](WindowId id, bool a) { mBackend->setActivated(id, a); },
        .requestClose = [this](WindowId id) {
            if (id == mSettings.window) {
                mWm.removeWindow(id);
                mSettings.window = 0;
            } else mBackend->requestClose(id);
        },
    });

    mApps = host.apps();
    // relative icon files live in the resources; bare names are icon-theme names (Linux)
    for (auto& app : mApps)
        if (!app.iconPath.empty() && app.iconPath[0] != '/' && app.iconPath[0] != '@' &&
            app.iconPath.find('/') != std::string::npos)
            app.iconPath = resources + "/" + app.iconPath;
    mEnv.create(*mGfx, mTheme);
    mScene->setIndirectLight(mEnv.indirectLight());
    mScene->setSkybox(mEnv.skybox());
    mBackground.create(*mGfx, mTheme, mRaster->image(resources + "/textures/sand.jpg", 1024),
                       mRaster->image(resources + "/textures/sunset_sky.png", 1024));
    mDock.create(*mGfx, mTheme, mApps, mScreen);
    mTopBar.create(*mGfx, mTheme, mScreen);
    mMenu.create(*mGfx);
    mWindows.create(*mGfx, mTheme, mBackend.get(), mSettings);
    updateWorkArea();
    if (options.autoplay) buildAutoplay();
    for (std::string const& spec : options.launch) {
        // "id" or "id:fullscreen": the second form is an app that asks for fullscreen itself
        std::string id = spec.substr(0, spec.find(':'));
        if (id == "settings") { openSettings(); continue; }
        for (AppInfo app : mApps) {
            if (app.id != id) continue;
            app.fullscreen = spec.find(":fullscreen") != std::string::npos;
            mBackend->launch(app);
        }
    }
    return true;
}

void Shell::applyFog() {
    View::FogOptions fog;
    fog.enabled = mTheme.fogOpacity > 0.0f;
    fog.distance = 45.0f * kDepthScale;
    fog.density = 0.008f / kDepthScale * mTheme.fogDensity;
    fog.height = -6.0f * kDepthScale;
    fog.heightFalloff = 0.06f / kDepthScale;
    fog.maximumOpacity = mTheme.fogOpacity;
    // the skybox is drawn at the far plane (700K): stop the fog just before it, past all scenery
    fog.cutOffDistance = mTheme.fogOnSky ? std::numeric_limits<float>::infinity() : 600.0f * kDepthScale;
    fog.color = { mTheme.fogColor.x, mTheme.fogColor.y, mTheme.fogColor.z };
    mView->setFogOptions(fog);
}

void Shell::setTheme(Theme const& theme) {
    ++mSettings.revision;
    mTheme = theme;
    mBackend->setPreferDark(theme.kind == Theme::Kind::Dark);   // clients follow the colour scheme
    // Sky, reflections and the sun are baked from the theme: rebuild them.
    mScene->setSkybox(nullptr);
    mScene->setIndirectLight(nullptr);
    mBackground.releaseEnvironment();
    mEnv.destroy(*mGfx);
    mEnv.create(*mGfx, mTheme);
    mScene->setIndirectLight(mEnv.indirectLight());
    mScene->setSkybox(mEnv.skybox());
    // Everything else just takes new colours; windows, the dock and their animations stay put.
    mBackground.setTheme(mTheme);
    mDock.setTheme(mTheme);
    mTopBar.setTheme(mTheme);
    mWindows.setTheme(mTheme);
    applyFog();
}

void Shell::setupView() {
    View& v = *mView;
    v.setPostProcessingEnabled(true);
    // MSAA / FXAA: off unless the settings window turns them on
    applyRenderSettings();

    View::AmbientOcclusionOptions ao;
    ao.radius = 1.2f;
    ao.intensity = 0.8f;
    ao.power = 1.2f;
    ao.quality = View::QualityLevel::MEDIUM;
    v.setAmbientOcclusionOptions(ao);

    View::BloomOptions bloom;
    bloom.strength = 0.04f;
    bloom.resolution = 512;
    bloom.levels = 7;
    bloom.threshold = true;
    bloom.quality = View::QualityLevel::HIGH;
    v.setBloomOptions(bloom);

    applyFog();

    v.setShadowType(View::ShadowType::PCSS);
    View::SoftShadowOptions soft;
    soft.penumbraScale = 2.5f;
    soft.penumbraRatioScale = 1.0f;
    v.setSoftShadowOptions(soft);

    mColorGrading = ColorGrading::Builder()
                        .quality(ColorGrading::QualityLevel::HIGH)
                        .toneMapper(&mToneMapper)
                        .build(*mEngine);
    v.setColorGrading(mColorGrading);

    Renderer::ClearOptions clear;
    clear.clearColor = { 0.95f, 0.9f, 0.92f, 1.0f };
    clear.clear = true;
    mRenderer->setClearOptions(clear);
    mCamera->setExposure(kExposure);
}

// Reduce effects before resolution. The overlay always stays at native size.
void Shell::setQualityLevel(int level) {
    mView->setShadowingEnabled(level < 1);
    auto ao = mView->getAmbientOcclusionOptions();
    ao.enabled = level < 2;
    mView->setAmbientOcclusionOptions(ao);
    auto bloom = mView->getBloomOptions();
    bloom.enabled = level < 3;
    mView->setBloomOptions(bloom);
    float scale = level >= 3 ? 0.75f : mHost->sceneScale();
    View::DynamicResolutionOptions dr;
    dr.enabled = scale != 1.0f;
    dr.minScale = dr.maxScale = { scale, scale };
    dr.homogeneousScaling = true;
    dr.quality = View::QualityLevel::HIGH;
    mView->setDynamicResolutionOptions(dr);
    if (getenv("FD_PERF")) std::printf("scene: level %d, scale %.2f\n", level, scale);
}

void Shell::resize() {
    Host::Output out = mHost->output();
    int pw = out.pixelW, ph = out.pixelH;
    float lw = out.pointW, lh = out.pointH;
    float dpr = lw > 0 ? float(pw) / lw : 1.0f;
    float s = mUiScale.value;
    mScreen.update(float(lw) / s, float(lh) / s, dpr * s);
    // rasterize text for where the scale is heading, not every animation step
    mScreen.dpr = dpr * mUiScale.target;
    if (pw != mPixelW || ph != mPixelH) {
        mPixelW = pw;
        mPixelH = ph;
        mView->setViewport({ 0, 0, uint32_t(pw), uint32_t(ph) });
        mOverlayView->setViewport({ 0, 0, uint32_t(pw), uint32_t(ph) });
    }
    mCamera->setProjection(mScreen.fovDeg, double(pw) / double(std::max(ph, 1)), 0.5, 700.0 * kDepthScale,
                           Camera::Fov::VERTICAL);
    float d = mScreen.distance;
    mCamera->lookAt({ 0, 0, d }, { 0, 0, 0 }, { 0, 1, 0 });
}

void Shell::setUiScale(float target) {
    mUiScale.target = std::clamp(std::round(target * 10.0f) / 10.0f, 0.7f, 2.0f);
}

void Shell::updateWorkArea() {
    float top = mTopBar.bottom() + 10.0f;
    float bottom = std::min(mDock.topY() - 4.0f, mScreen.hPt - 156.0f);
    mWm.setWorkArea({ 12.0f, top, mScreen.wPt - 24.0f, std::max(bottom - top, 200.0f) });
    mWm.setOutput({ 0.0f, 0.0f, mScreen.wPt, mScreen.hPt });
}

bool Shell::fullscreenOnTop() const {
    WindowId top = mWm.topmostOn(mWm.workspace());
    Window const* w = top ? mWm.find(top) : nullptr;
    return w && w->fullscreen;
}

// ---- input ----------------------------------------------------------------------------------

void Shell::outputChanged() {
    resize();
    updateWorkArea();
    mWm.fitToWorkArea();
}

void Shell::pointerMotion(float x, float y) {
    onPointerMove(x / mUiScale.value, y / mUiScale.value);
}

void Shell::pointerButton(uint32_t button, bool pressed, uint32_t mods) {
    float x = mPointerX, y = mPointerY;
    if (pressed) mButtonsDown |= 1u << (button & 31);
    else mButtonsDown &= ~(1u << (button & 31));
    if (button != kButtonLeft) {
        // other buttons only matter to clients (context menus, middle-click paste)
        WindowId target = mPointerGrab ? mPointerGrab : mPointerFocus;
        if (target) {
            if (pressed && !mPointerGrab) mPointerGrab = target;
            mBackend->pointerButton(target, button, pressed);
        }
        if (!mButtonsDown) mPointerGrab = kNoWindow;
        return;
    }
    if (pressed) {
        // count clicks: quick presses close together make a double-click
        double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        bool again = now - mLastClickTime < 0.4 && std::abs(x - mLastClickX) < 5 && std::abs(y - mLastClickY) < 5;
        mClicks = again ? mClicks + 1 : 1;
        mLastClickTime = now;
        mLastClickX = x;
        mLastClickY = y;
        onPointerDown(x, y, mClicks, mods);
    } else {
        onPointerUp();
    }
}

void Shell::pointerAxis(float dx, float dy) {
    WindowId target = mPointerGrab ? mPointerGrab : mPointerFocus;
    if (target) mBackend->pointerAxis(target, dx, dy);
}

void Shell::pointerLeave() {
    mDock.clearPointer();
    mTopBar.setPointer(-1, -1);
    if (mPointerFocus && !mPointerGrab) {
        mBackend->pointerLeave(mPointerFocus);
        mPointerFocus = kNoWindow;
    }
}

void Shell::key(KeyEvent const& k) {
    if (k.pressed && onShortcut(k)) {
        mKeysTaken.push_back(k.code);   // its release stays with the shell too
        return;
    }
    auto taken = std::find(mKeysTaken.begin(), mKeysTaken.end(), k.code);
    if (!k.pressed && taken != mKeysTaken.end()) {
        mKeysTaken.erase(taken);
        return;
    }
    if (WindowId f = mWm.focused()) mBackend->key(f, k.code, k.pressed);
}

bool Shell::contentPoint(WindowId id, float x, float y, float& sx, float& sy) const {
    Window const* w = mWm.find(id);
    if (!w || id == mSettings.window) return false;
    float title = w->fullscreen || w->clientDecorated ? 0.0f : WindowLayer::kTitleH;
    sx = x - w->rect.x;
    sy = y - w->rect.y - title;
    return true;
}

void Shell::forwardPointer(float x, float y) {
    // a button held in a client: it keeps getting the pointer wherever it goes
    float sx, sy;
    if (mPointerGrab) {
        if (contentPoint(mPointerGrab, x, y, sx, sy)) mBackend->pointerMotion(mPointerGrab, sx, sy);
        return;
    }
    WindowLayer::Hit wh = mDrag == Drag::None ? mWindows.hitTest(x, y, mWm) : WindowLayer::Hit{};
    bool overChrome = !fullscreenOnTop() && (mTopBar.hitTest(x, y).kind != TopBar::Hit::None || mDock.hitTest(x, y).any());
    WindowId over = !overChrome && wh.part == WindowLayer::Part::Content ? wh.id : kNoWindow;
    if (over == mSettings.window) over = kNoWindow;
    if (over != mPointerFocus) {
        if (mPointerFocus) mBackend->pointerLeave(mPointerFocus);
        mPointerFocus = over;
        mCursorIndex = -1;   // the client sets its own cursor inside; ours again outside
        if (over && contentPoint(over, x, y, sx, sy)) mBackend->pointerEnter(over, sx, sy);
        return;
    }
    if (over && contentPoint(over, x, y, sx, sy)) mBackend->pointerMotion(over, sx, sy);
}

void Shell::onPointerMove(float x, float y) {
    mPointerX = x;
    mPointerY = y;
    forwardPointer(x, y);
    if (mPointerGrab) return;   // dragging inside a client: the desktop doesn't react
    if (mDrag == Drag::Move) {
        mWm.move(mDragWindow, x - mGrabX, y - mGrabY);
        return;
    }
    if (mDrag == Drag::Resize) {
        Rect r = mResizeStart;
        float dx = x - mGrabX, dy = y - mGrabY;
        Window const* w = mWm.find(mDragWindow);
        float minW = w ? w->minW : 320, minH = w ? w->minH : 200;
        if (mResizeEdges & WindowLayer::Right) r.w = std::max(minW, r.w + dx);
        if (mResizeEdges & WindowLayer::Bottom) r.h = std::max(minH, r.h + dy);
        if (mResizeEdges & WindowLayer::Left) {
            float nw = std::max(minW, r.w - dx);
            r.x += r.w - nw;
            r.w = nw;
        }
        if (mResizeEdges & WindowLayer::Top) {
            float nh = std::max(minH, r.h - dy);
            r.y += r.h - nh;
            r.h = nh;
        }
        mWm.resize(mDragWindow, r);
        return;
    }

    // an open menu: it follows the pointer; over another title of the menu bar, that menu opens
    if (mMenu.isOpen()) {
        mMenu.setPointer(x, y);
        TopBar::Hit th = mTopBar.hitTest(x, y);
        if (th.kind == TopBar::Hit::Menu && th.index != mMenu.owner())
            openMenu(th.index);
    }

    // a fullscreen window on top: the menu bar and dock are covered; its title strip slides
    // down when the pointer touches the top edge, and stays while the pointer is on it
    bool fsTop = fullscreenOnTop();
    mWindows.setReveal(fsTop && (y < 3.0f || (mWindows.revealShown() && y < WindowLayer::kTitleH + 8.0f)));
    if (!fsTop) mTopBar.setPointer(x, y);
    WindowLayer::Hit wh = mWindows.hitTest(x, y, mWm);
    bool overChrome = !fsTop && mTopBar.hitTest(x, y).kind != TopBar::Hit::None;
    Dock::Hit dh = overChrome || fsTop ? Dock::Hit{} : mDock.hitTest(x, y);
    if (!overChrome && !dh.any()) {
        mWindows.setHover(wh);
    } else {
        mWindows.setHover({});
    }
    // the dock magnifies even under windows' shadows, but not while a window is grabbed
    if (!fsTop) mDock.setPointer(x, y);
    if (overChrome || dh.item >= 0 || (wh.id && wh.id == mSettings.window && wh.part == WindowLayer::Part::Content)) updateCursor({});
    else if (wh.part != WindowLayer::Part::Content) updateCursor(wh);   // over content, the client picks it
}

void Shell::onPointerDown(float x, float y, int clicks, uint32_t mods) {
    bool fsTop = fullscreenOnTop();   // menu bar and dock are covered by a fullscreen window
    TopBar::Hit th = fsTop ? TopBar::Hit{} : mTopBar.hitTest(x, y);
    // 0. an open menu: a click on it picks an item; anywhere else closes it (and, except on
    // the title it belongs to, does what it would have done anyway)
    if (mMenu.isOpen()) {
        MenuPanel::Hit mh = mMenu.hitTest(x, y);
        if (mh.inside) {
            if (mh.item >= 0) runMenuItem(mMenu.items()[size_t(mh.item)], mh.part);
            return;
        }
        int owner = mMenu.owner();
        mMenu.close();
        if (th.kind == TopBar::Hit::Menu && th.index == owner)
            return;
    }
    // 1. menu bar
    if (th.kind != TopBar::Hit::None) {
        mTopBar.press(th);
        if (th.kind == TopBar::Hit::Workspace) mWm.switchWorkspace(th.index);
        if (th.kind == TopBar::Hit::Menu) openMenu(th.index);
        if (th.kind == TopBar::Hit::Status) {
            switch (th.index) {
                case TopBar::Hit::kSettings: openSettings(); break;
                case TopBar::Hit::Bluetooth: launchTool(Settings::Bluetooth); break;
                case TopBar::Hit::Wifi: launchTool(Settings::Wifi); break;
                case TopBar::Hit::Battery: case TopBar::Hit::Monitor: launchTool(Settings::Monitor); break;
                case TopBar::Hit::Audio: launchTool(Settings::Audio); break;
            }
        }
        if (th.kind == TopBar::Hit::Status && th.index == TopBar::Hit::kThemeToggle)
            toggleTheme();
        return;
    }
    // 2. dock + corner cube
    Dock::Hit dh = fsTop ? Dock::Hit{} : mDock.hitTest(x, y);
    if (dh.item >= 0) {
        if (mApps[size_t(dh.item)].id == "settings") { openSettings(); return; }
        if (mods & (kModAlt | kModCtrl)) {
            // ⌥-click: start a new window of the app fullscreen, as a game would
            AppInfo app = mApps[size_t(dh.item)];
            app.fullscreen = (mods & kModAlt) != 0;
            if (app.id == "chrome" || app.id == "cursor") app.exec += " --new-window";
            if (app.id == "firefox") app.exec += " --new-window about:blank";
            mDock.bounce(dh.item);
            mBackend->launch(app);
            return;
        }
        activateApp(dh.item);
        return;
    }
    if (dh.tray) return;

    // 3. windows
    WindowLayer::Hit wh = mWindows.hitTest(x, y, mWm);
    if (wh.id != kNoWindow) {
        Window const* w = mWm.find(wh.id);
        switch (wh.part) {
            case WindowLayer::Part::Close: mWm.close(wh.id); break;
            case WindowLayer::Part::Minimize: mWm.setMinimized(wh.id, true); break;
            case WindowLayer::Part::Zoom: mWm.toggleFullscreen(wh.id); break;
            case WindowLayer::Part::Title:
                mWm.focus(wh.id);
                if (clicks >= 2) {
                    mWm.toggleMaximized(wh.id);   // double-click the title bar: fill the work area
                } else if (!w->fullscreen) {
                    mDrag = Drag::Move;
                    mDragWindow = wh.id;
                    mMoveStart = w->rect;
                    mGrabX = x - w->rect.x;
                    mGrabY = y - w->rect.y;
                    mWindows.setInteractive(wh.id);
                }
                break;
            case WindowLayer::Part::Edge:
                mWm.focus(wh.id);
                mDrag = Drag::Resize;
                mDragWindow = wh.id;
                mResizeEdges = wh.edges;
                mResizeStart = w->rect;
                mGrabX = x;
                mGrabY = y;
                mWindows.setInteractive(wh.id);
                break;
            case WindowLayer::Part::Content:
                mWm.focus(wh.id);
                if (wh.id == mSettings.window) {
                    float title = w->fullscreen ? 0 : WindowLayer::kTitleH;
                    int row = mSettings.hit(y - w->rect.y - title, w->rect.h - title);
                    if (row >= 0) {
                        mSettings.change(row, x < w->rect.x + w->rect.w - 78 ? -1 : 1);
                        applySettings();
                    }
                    break;
                }
                mPointerGrab = wh.id;   // implicit grab until the button is released
                mBackend->pointerButton(wh.id, kButtonLeft, true);
                break;
            default: break;
        }
        return;
    }
    // 4. bare desktop: nothing focused
    mWm.clearFocus();
}

void Shell::onPointerUp() {
    if (mPointerGrab) {
        mBackend->pointerButton(mPointerGrab, kButtonLeft, false);
        if (!(mButtonsDown & ~(1u << (kButtonLeft & 31)))) mPointerGrab = kNoWindow;
        forwardPointer(mPointerX, mPointerY);   // the pointer may be over another surface now
    }
    if (mDrag == Drag::Move && mDragWindow) {
        // dropped on a desktop's number in the menu bar: the window goes there (where it was
        // before the drag), and the desktop with it
        TopBar::Hit th = mTopBar.hitTest(mPointerX, mPointerY);
        Window const* w = mWm.find(mDragWindow);
        if (w && th.kind == TopBar::Hit::Workspace) {
            mWm.move(mDragWindow, mMoveStart.x, mMoveStart.y);
            if (th.index != w->workspace) carryToWorkspace(mDragWindow, th.index);
        }
    }
    mDrag = Drag::None;
    mDragWindow = kNoWindow;
    mEdgeTime = 0;
    mEdgeArmed = true;
    mWindows.setInteractive(kNoWindow);
}

bool Shell::onShortcut(KeyEvent const& k) {
    bool cmd = k.mods & kModSuper;
    bool ctrl = k.mods & kModCtrl;
    bool shift = k.mods & kModShift;
    WindowId f = mWm.focused();
    // (no ⌘+ / ⌘- / ⌘0: apps zoom with those; the UI scale is in the settings window)
    if (cmd && k.key == ',') {
        openSettings();
    } else if (cmd && k.key == kKeyReturn) {
        launchTool(Settings::Terminal);
    } else if (mMenu.isOpen() && k.key == kKeyEscape) {
        mMenu.close();
    } else if (cmd && k.key == 'n') {
        int i = mDock.indexOf(mWm.focusedApp());
        if (mWm.focusedApp() == "settings") openSettings();
        else if (!mApps.empty()) mBackend->launch(i >= 0 ? mApps[size_t(i)] : mApps[0]);
    } else if (cmd && k.key == 'w' && f) {
        mWm.close(f);
    } else if (cmd && k.key == 'm' && f) {
        mWm.setMinimized(f, true);
    } else if (cmd && ctrl && k.key == 'f' && f) {
        mWm.toggleFullscreen(f);
    } else if (cmd && k.key == 'f' && f) {
        mWm.toggleMaximized(f);
    } else if (ctrl && (k.key == kKeyLeft || k.key == kKeyRight)) {
        // with ⇧, or while a window is being dragged, the window comes along
        int ws = std::clamp(mWm.workspace() + (k.key == kKeyLeft ? -1 : 1), 0, WindowManager::kWorkspaceCount - 1);
        WindowId carry = mDrag == Drag::Move ? mDragWindow : (shift ? f : kNoWindow);
        if (carry) carryToWorkspace(carry, ws);
        else mWm.switchWorkspace(ws);
    } else if (ctrl && k.key >= '1' && k.key <= '4') {
        int ws = int(k.key - '1');
        WindowId carry = mDrag == Drag::Move ? mDragWindow : (shift ? f : kNoWindow);
        if (carry) carryToWorkspace(carry, ws);
        else mWm.switchWorkspace(ws);
    } else if (cmd && k.key == 'q') {
        mQuit = true;
    } else {
        return false;
    }
    return true;
}

void Shell::carryToWorkspace(WindowId id, int ws) {
    ws = std::clamp(ws, 0, WindowManager::kWorkspaceCount - 1);
    mWm.moveToWorkspace(id, ws);
    mWm.switchWorkspace(ws);
    mWm.focus(id);
}

void Shell::applyRenderSettings() {
    mView->setAntiAliasing(mSettings.fxaa ? View::AntiAliasing::FXAA : View::AntiAliasing::NONE);
    View::MultiSampleAntiAliasingOptions msaa;
    msaa.enabled = mSettings.msaa;
    msaa.sampleCount = 4;
    mView->setMultiSampleAntiAliasingOptions(msaa);
}

void Shell::sendKeys(WindowId id, std::vector<uint32_t> const& codes) {
    for (uint32_t c : codes) mBackend->key(id, c, true);
    for (auto it = codes.rbegin(); it != codes.rend(); ++it) mBackend->key(id, *it, false);
}

namespace {
// what the menus' items do
enum MenuId {
    kNewWindow = 1, kCloseWindow, kQuitApp, kQuitDesktop, kOpenSettings,
    kUndo, kRedo, kCut, kCopy, kPaste, kSelectAll,
    kFullscreen, kMaximize, kDarkMode, kNextDesktop, kPrevDesktop,
    kMinimize, kMoveToDesktop,   // + desktop index
};
// evdev key codes, for the Edit menu (sent with Ctrl, as Linux apps expect)
constexpr uint32_t kEvCtrl = 29, kEvShift = 42, kEvZ = 44, kEvX = 45, kEvC = 46, kEvV = 47, kEvA = 30;
} // namespace

std::vector<MenuItem> Shell::menuItems(int owner) const {
    using K = MenuItem;
    WindowId f = mWm.focused();
    Window const* w = f ? mWm.find(f) : nullptr;
    bool has = w != nullptr;
    int fi = mDock.indexOf(mWm.focusedApp());
    std::string app = has && fi >= 0 ? mApps[size_t(fi)].name : "";
    switch (owner) {
        case 0:   // the app's menu (the bold name)
            if (!has)
                return { { K::Info, "Filament Desktop", "" },
                         { K::Separator },
                         { K::Action, "Desktop Settings\u2026", "", false, true, kOpenSettings },
                         { K::Separator },
                         { K::Action, "Quit Filament Desktop", "\u2318Q", false, true, kQuitDesktop } };
            return { { K::Action, "New " + app + " Window", "\u2318N", false, true, kNewWindow },
                     { K::Separator },
                     { K::Action, "Desktop Settings\u2026", "", false, true, kOpenSettings },
                     { K::Separator },
                     { K::Action, "Quit " + app, "", false, true, kQuitApp } };
        case 1:   // File
            return { { K::Action, "New Window", "\u2318N", false, !mApps.empty(), kNewWindow },
                     { K::Action, "Close Window", "\u2318W", false, has, kCloseWindow } };
        case 2:   // Edit: the app's own shortcuts, sent to it
            return { { K::Action, "Undo", "\u2303Z", false, has, kUndo },
                     { K::Action, "Redo", "\u21e7\u2303Z", false, has, kRedo },
                     { K::Separator },
                     { K::Action, "Cut", "\u2303X", false, has, kCut },
                     { K::Action, "Copy", "\u2303C", false, has, kCopy },
                     { K::Action, "Paste", "\u2303V", false, has, kPaste },
                     { K::Action, "Select All", "\u2303A", false, has, kSelectAll } };
        case 3:   // View
            return { { K::Action, has && w->fullscreen ? "Exit Full Screen" : "Enter Full Screen", "\u2303\u2318F", false, has, kFullscreen },
                     { K::Action, has && w->maximized ? "Restore Size" : "Fill Screen", "\u2318F", false, has, kMaximize },
                     { K::Separator },
                     { K::Toggle, "Dark Mode", "", mTheme.kind == Theme::Kind::Dark, true, kDarkMode },
                     { K::Separator },
                     { K::Action, "Next Desktop", "\u2303\u2192", false, mWm.workspace() < WindowManager::kWorkspaceCount - 1, kNextDesktop },
                     { K::Action, "Previous Desktop", "\u2303\u2190", false, mWm.workspace() > 0, kPrevDesktop } };
        case 4: {   // Window
            std::vector<MenuItem> items = { { K::Action, "Minimize", "\u2318M", false, has, kMinimize }, { K::Separator } };
            for (int i = 0; i < WindowManager::kWorkspaceCount; ++i)
                items.push_back({ K::Action, "Move to Desktop " + std::to_string(i + 1), "\u21e7\u2303" + std::to_string(i + 1),
                                  false, has && w->workspace != i, kMoveToDesktop + i });
            return items;
        }
        case 5:   // Help: how things are done
            return { { K::Info, "Switch desktop", "\u2303 1\u20134" },
                     { K::Info, "Next or previous desktop", "\u2303\u2190  \u2303\u2192" },
                     { K::Separator },
                     { K::Info, "Take a window to a desktop", "\u21e7\u2303 1\u20134" },
                     { K::Info, "Take it along, one desktop over", "\u21e7\u2303\u2190  \u21e7\u2303\u2192" },
                     { K::Info, "While dragging a window", "\u2303\u2190  \u2303\u2192" },
                     { K::Info, "Or drag it against the screen edge", "" },
                     { K::Info, "Or drop it on a desktop number", "" },
                     { K::Separator },
                     { K::Info, "Full screen", "\u2303\u2318F" },
                     { K::Info, "Close window", "\u2318W" },
                     { K::Info, "New window here", "Ctrl-click in the dock" },
                     { K::Info, "Open in full screen", "\u2325-click in the dock" } };
    }
    return {};
}

void Shell::openMenu(int owner) {
    float2 a = mTopBar.menuAnchor(owner);
    mMenu.open(owner, menuItems(owner), a.x, a.y);
    mMenu.setPointer(mPointerX, mPointerY);
}

void Shell::runMenuItem(MenuItem const& item, int part) {
    WindowId f = mWm.focused();
    bool keepOpen = false;
    switch (item.id) {
        case kNewWindow: {
            int i = mDock.indexOf(mWm.focusedApp());
            if (mWm.focusedApp() == "settings") openSettings();
            else if (!mApps.empty()) mBackend->launch(i >= 0 ? mApps[size_t(i)] : mApps[0]);
            break;
        }
        case kCloseWindow: if (f) mWm.close(f); break;
        case kQuitApp:
            for (WindowId id : mWm.windowsOfApp(mWm.focusedApp())) mWm.close(id);
            break;
        case kQuitDesktop: mQuit = true; break;
        case kOpenSettings: openSettings(); return;
        case kUndo: if (f) sendKeys(f, { kEvCtrl, kEvZ }); break;
        case kRedo: if (f) sendKeys(f, { kEvCtrl, kEvShift, kEvZ }); break;
        case kCut: if (f) sendKeys(f, { kEvCtrl, kEvX }); break;
        case kCopy: if (f) sendKeys(f, { kEvCtrl, kEvC }); break;
        case kPaste: if (f) sendKeys(f, { kEvCtrl, kEvV }); break;
        case kSelectAll: if (f) sendKeys(f, { kEvCtrl, kEvA }); break;
        case kFullscreen: if (f) mWm.toggleFullscreen(f); break;
        case kMaximize: if (f) mWm.toggleMaximized(f); break;
        case kDarkMode:
            toggleTheme();
            keepOpen = true;
            break;
        case kNextDesktop: mWm.switchWorkspace(mWm.workspace() + 1); break;
        case kPrevDesktop: mWm.switchWorkspace(mWm.workspace() - 1); break;
        case kMinimize: if (f) mWm.setMinimized(f, true); break;
        default:
            if (item.id >= kMoveToDesktop && item.id < kMoveToDesktop + WindowManager::kWorkspaceCount && f)
                carryToWorkspace(f, item.id - kMoveToDesktop);
            break;
    }
    if (keepOpen) mMenu.setItems(menuItems(mMenu.owner()));
    else mMenu.close();
}

void Shell::openSettings() {
    mMenu.close();
    if (mSettings.window) {
        mWm.moveToWorkspace(mSettings.window, mWm.workspace());
        mWm.focus(mSettings.window);
    } else {
        mSettings.window = mWm.addWindow("settings", "Desktop Settings", 460, 510);
    }
}

void Shell::toggleTheme() {
    mSettings.theme = mTheme.kind == Theme::Kind::Dark ? "Light" : "Dark";
    applySettings();
}

void Shell::applySettings() {
    if (!mOptions.autoplay) mSettings.save();
    applyRenderSettings();
    setUiScale(mSettings.scale * 0.1f);
    if (mSettings.dark() != (mTheme.kind == Theme::Kind::Dark))
        setTheme(mSettings.dark() ? Theme::dark() : Theme::light());
}

void Shell::launchTool(int row) {
    auto app = mSettings.launchTool(row);
    mBackend->launch(app);
}

void Shell::activateApp(int i) {
    AppInfo const& app = mApps[size_t(i)];
    auto windows = mWm.windowsOfApp(app.id);
    if (windows.empty()) {
        mDock.bounce(i);
        mBackend->launch(app);
        return;
    }
    if (mWm.focusedApp() == app.id) {
        // already in front: another click opens another window
        mBackend->launch(app);
        return;
    }
    WindowId target = mWm.topmostOn(mWm.workspace(), &app.id);
    if (!target) target = windows.back();
    mWm.focus(target);
}

void Shell::updateCursor(WindowLayer::Hit const& h) {
    int c = 0;
    if (h.part == WindowLayer::Part::Edge) {
        int e = h.edges;
        bool lr = e & (WindowLayer::Left | WindowLayer::Right), tb = e & (WindowLayer::Top | WindowLayer::Bottom);
        if (lr && tb) {
            bool nwse = ((e & WindowLayer::Left) && (e & WindowLayer::Top)) ||
                        ((e & WindowLayer::Right) && (e & WindowLayer::Bottom));
            c = nwse ? 4 : 5;
        } else {
            c = lr ? 2 : 3;
        }
    }
    if (c != mCursorIndex) {
        CursorShape shapes[] = { CursorShape::Default, CursorShape::Pointer, CursorShape::ResizeEW,
                                 CursorShape::ResizeNS, CursorShape::ResizeNWSE, CursorShape::ResizeNESW };
        mHost->setCursor(shapes[c]);
        mCursorIndex = c;
    }
}

// ---- frame ----------------------------------------------------------------------------------

std::string Shell::clockString() const {
    std::time_t now = std::time(nullptr);
    std::tm lt{};
    localtime_r(&now, &lt);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%a %b %e  %l:%M %p", &lt);
    // collapse the padding that %e / %l insert for single digits
    std::string s(buf), out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == ' ' && i + 1 < s.size() && s[i + 1] == ' ' && (i + 2 < s.size() && s[i + 2] == ' ')) continue;
        out += s[i];
    }
    return out;
}

// Scripted demo used by --autoplay: drives the same input handlers as real mouse events.
void Shell::buildAutoplay() {
    auto clickAt = [this](float x, float y) {
        onPointerMove(x, y);
        onPointerDown(x, y, 1);
        onPointerUp();
    };
    auto clickApp = [this, clickAt](char const* id) {
        float2 p = mDock.anchorOf(id);
        clickAt(p.x, p.y);
    };
    auto titleOf = [this](char const* app) -> float2 {
        auto ws = mWm.windowsOfApp(app);
        if (ws.empty()) return { -1, -1 };
        Rect r = mWm.find(ws.back())->rect;
        return { r.x + r.w * 0.5f, r.y + 14.0f };
    };
    auto& a = mAutoplay;
    a.push_back({ 0.8, [=] { clickApp("files"); } });
    a.push_back({ 1.6, [=] { clickApp("spotify"); } });
    a.push_back({ 2.4, [=] { clickApp("ghostty"); } });
    // drag the Music window by its title bar
    a.push_back({ 3.4, [=, this] {
        float2 p = titleOf("spotify");
        onPointerMove(p.x, p.y);
        onPointerDown(p.x, p.y, 1);
        mGrabStartX = p.x;
        mGrabStartY = p.y;
    } });
    for (int i = 1; i <= 24; ++i) {
        a.push_back({ 3.4 + i * 0.03, [=, this] {
            float u = float(i) / 24.0f;
            onPointerMove(mGrabStartX - 340.0f * u, mGrabStartY + 70.0f * u);
        } });
    }
    a.push_back({ 4.3, [=, this] { onPointerUp(); } });
    // hover the dock to show magnification
    a.push_back({ 5.0, [=, this] { float2 p = mDock.anchorOf("docker"); onPointerMove(p.x + 10.0f, p.y); } });
    // Minimize the focused window.
    a.push_back({ 6.0, [=, this] {
        if (!mWm.focused()) return;
        Rect r = mWm.find(mWm.focused())->rect;
        clickAt(r.x + r.w - 68.0f, r.y + 16.0f);
    } });
    // switch to desktop 2, open a browser there, come back, close the top window
    a.push_back({ 7.0, [=, this] { float2 p = mTopBar.workspaceCenter(1); clickAt(p.x, p.y); } });
    a.push_back({ 8.0, [=] { clickApp("chrome"); } });
    a.push_back({ 9.2, [=, this] { float2 p = mTopBar.workspaceCenter(0); clickAt(p.x, p.y); } });
    a.push_back({ 10.2, [=, this] {
        if (!mWm.focused()) return;
        Rect r = mWm.find(mWm.focused())->rect;
        clickAt(r.x + r.w - 18.0f, r.y + 16.0f);
    } });
    a.push_back({ 10.6, [=, this] { onPointerMove(mScreen.wPt * 0.5f, mScreen.hPt * 0.5f); } });
    // Resize the focused window from its bottom-right corner.
    a.push_back({ 11.0, [=, this] {
        if (!mWm.focused()) return;
        Rect r = mWm.find(mWm.focused())->rect;
        mGrabStartX = r.x + r.w - 1.0f;
        mGrabStartY = r.y + r.h - 1.0f;
        onPointerMove(mGrabStartX, mGrabStartY);
        onPointerDown(mGrabStartX, mGrabStartY, 1);
    } });
    for (int i = 1; i <= 20; ++i)
        a.push_back({ 11.0 + i * 0.03, [=, this] {
            float u = float(i) / 20.0f;
            onPointerMove(mGrabStartX - 220.0f * u, mGrabStartY - 120.0f * u);
        } });
    a.push_back({ 11.8, [=, this] { onPointerUp(); } });
    // flip to the other theme with the top bar's switch
    a.push_back({ 15.0, [=, this] {
        float2 p = mTopBar.statusCenter(TopBar::Hit::kThemeToggle);
        clickAt(p.x, p.y);
    } });
    // Zoom the whole desktop to 120%.
    a.push_back({ 13.4, [=, this] { mSettings.scale = 12; setUiScale(1.2f); } });
    // double-click the title bar: maximize (fill the work area)
    a.push_back({ 12.6, [=, this] {
        if (!mWm.focused()) return;
        Rect r = mWm.find(mWm.focused())->rect;
        onPointerMove(r.cx(), r.y + 16.0f);
        onPointerDown(r.cx(), r.y + 16.0f, 2);
        onPointerUp();
    } });
    // expand button: fullscreen; then reveal the title strip at the top edge and leave again
    a.push_back({ 17.0, [=, this] {
        if (!mWm.focused()) return;
        Rect r = mWm.find(mWm.focused())->rect;
        clickAt(r.x + r.w - 43.0f, r.y + 16.0f);
    } });
    a.push_back({ 19.0, [=, this] { onPointerMove(mScreen.wPt * 0.5f, 1.0f); } });
    a.push_back({ 19.4, [=, this] { onPointerMove(mScreen.wPt * 0.5f, 14.0f); } });
    a.push_back({ 20.5, [=, this] { clickAt(mScreen.wPt - 43.0f, 16.0f); } });
    // open the Edit menu and hover an item (the next click closes it)
    a.push_back({ 5.3, [=, this] { float2 p = mTopBar.menuAnchor(2); clickAt(p.x + 14.0f, 22.0f); } });
    a.push_back({ 5.5, [=, this] { float2 p = mTopBar.menuAnchor(2); onPointerMove(p.x + 40.0f, p.y + 72.0f); } });
    // Open Settings and toggle the frame rate.
    a.push_back({ 21.5, [=, this] {
        float2 p = mTopBar.statusCenter(TopBar::Hit::kSettings);
        clickAt(p.x, p.y);
    } });
    a.push_back({ 21.9, [=, this] {
        if (auto* w = mWm.find(mSettings.window))
            clickAt(w->rect.x + w->rect.w - 32, w->rect.y + WindowLayer::kTitleH +
                    Settings::rowCenter(Settings::Fps, w->rect.h - WindowLayer::kTitleH));
    } });
    // the last desktop: the landscape has moved over with the camera
    a.push_back({ 22.4, [=, this] { mMenu.close(); float2 p = mTopBar.workspaceCenter(3); clickAt(p.x, p.y); } });
    // steps run in time order whatever order they were listed in
    std::stable_sort(a.begin(), a.end(), [](auto const& x, auto const& y) { return x.at < y.at; });
}

void Shell::runAutoplay() {
    while (mAutoplayStep < mAutoplay.size() && mTime >= mAutoplay[mAutoplayStep].at) mAutoplay[mAutoplayStep++].run();
}

bool Shell::frame(float dt) {
    double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    double elapsed = mLastTick ? now - mLastTick : 0;
    mLastTick = now;
    mTime += dt;
    // light perf log for development (FD_PERF=1)
    mPerfTime += elapsed;
    if (mPerfTime >= 5.0 && getenv("FD_PERF")) {
        std::printf("perf: %.1f fps (%.2f ms/frame), GPU %.2f ms/frame, %d%% direct\n", mPerfFrames / mPerfTime,
                    mPerfFrames ? mPerfTime * 1000.0 / mPerfFrames : 0, mPerfGpuFrames ? mPerfGpuMs / mPerfGpuFrames : 0.0,
                    mPerfFrames ? 100 * mPerfDirectFrames / mPerfFrames : 0);
        std::fflush(stdout);
        mPerfGpuMs = 0;
        mPerfGpuFrames = mPerfDirectFrames = 0;
        mPerfTime = 0;
        mPerfFrames = 0;
    } else if (mPerfTime >= 5.0) {
        mPerfTime = 0;
        mPerfFrames = 0;
    }
    if (getenv("FD_PERF")) {
        auto info = mRenderer->getFrameInfoHistory(1);
        if (!info.empty() && info[0].gpuFrameDuration > 0 && info[0].frameId != mLastGpuFrame) {
            mLastGpuFrame = info[0].frameId;
            mPerfGpuMs += double(info[0].gpuFrameDuration) * 1e-6;
            ++mPerfGpuFrames;
        }
    }
    if (mOptions.autoplay) runAutoplay();
    // the frame rate the settings window can show, counted over half seconds
    mFpsTime += elapsed;
    if (mFpsTime >= 0.5) {
        mFpsShown = int(std::lround(mFpsFrames / mFpsTime));
        mFpsFrames = 0;
        mFpsTime = 0;
    }
    // a window dragged against the left or right edge of the screen for a moment is carried
    // over to the desktop on that side
    if (mDrag == Drag::Move && mDragWindow) {
        bool left = mPointerX <= 2.0f, right = mPointerX >= mScreen.wPt - 2.0f;
        if (!left && !right) {
            mEdgeArmed = true;
            mEdgeTime = 0;
        } else if (mEdgeArmed) {
            mEdgeTime += dt;
            int ws = mWm.workspace() + (left ? -1 : 1);
            if (mEdgeTime > 0.4f && ws >= 0 && ws < WindowManager::kWorkspaceCount) {
                carryToWorkspace(mDragWindow, ws);
                mEdgeArmed = false;
                mEdgeTime = 0;
            }
        }
    }
    mBackend->setOutputScale(mScreen.dpr);
    mBackend->dispatch();
    if (!mUiScale.settled(1e-4f)) {
        mUiScale.update(dt);
        resize();
        updateWorkArea();
        mWm.fitToWorkArea();
    }
    updateWorkArea();

    mBatteryClock += elapsed;
    if (mBatteryClock >= 15) {
        mBatteryClock = 0;
        mBattery = mHost->battery(mCharging);
        if (mSettings.theme == "Dynamic" && mSettings.dark() != (mTheme.kind == Theme::Kind::Dark))
            setTheme(mSettings.dark() ? Theme::dark() : Theme::light());
    }

    float t = float(mTime);
    // Direct mode (decided from last frame's settled state): a fullscreen window covers the
    // output, so the desktop behind it is neither animated nor drawn.
    mDirect = mWindows.directWindow(mWm) != kNoWindow;
    Dock::State ds;
    for (WindowId id : mWm.stack()) ds.running.insert(mWm.find(id)->appId);
    ds.focusedApp = mWm.focusedApp();
    if (!mDirect) mDock.update(*mGfx, t, dt, mScreen, ds);

    TopBar::State ts;
    ts.workspace = mWm.workspace();
    for (int i = 0; i < WindowManager::kWorkspaceCount; ++i) ts.windowsPerWorkspace.push_back(mWm.windowCountOn(i));
    int fi = mDock.indexOf(ds.focusedApp);
    ts.appName = ds.focusedApp == "settings" ? "Settings" : fi >= 0 ? mApps[size_t(fi)].name : "Desktop";
    ts.clock = clockString();
    ts.battery = mBattery;
    ts.charging = mCharging;
    int presented = mHost->presentedFps();
    ts.fps = mSettings.fps ? (presented >= 0 ? presented : mFpsShown) : -1;
    if (mMenu.isOpen()) ts.openMenu = mMenu.owner();
    if (!mDirect) mTopBar.update(*mGfx, t, dt, mScreen, ts);
    if (fullscreenOnTop()) mMenu.close();
    if (mMenu.isOpen()) {   // (the UI scale may have moved the menu bar's items)
        float2 an = mTopBar.menuAnchor(mMenu.owner());
        mMenu.setAnchor(an.x, an.y);
    }
    mMenu.update(*mGfx, dt, mScreen, mTheme);

    mWindows.update(*mGfx, t, dt, mWm, mScreen, mDock);

    float2 p{ 0.0f };
    if (mPointerX >= 0) p = { mPointerX / mScreen.wPt * 2.0f - 1.0f, mPointerY / mScreen.hPt * 2.0f - 1.0f };
    if (!mDirect) mBackground.update(*mGfx, t, dt, p, mScreen, mWindows.scroll());

    bool rendered = mRenderer->beginFrame(mSwapChain);
    if (rendered) {
        ++mFpsFrames;
        ++mPerfFrames;
        if (mDirect) {
            // only the fullscreen window: the overlay view alone, opaque, its layer only
            mOverlayView->setBlendMode(View::BlendMode::OPAQUE);
            mOverlayView->setVisibleLayers(0xff, WindowLayer::kDirectLayer);
            ++mPerfDirectFrames;
        } else {
            if (mBackground.wantsEnvironmentCapture())
                mBackground.captureEnvironment(*mRenderer, mEnv.skybox(), mEnv.indirectLight(), mEnv.sun(),
                                               mView->getFogOptions());
            mRenderer->render(mView);
            mOverlayView->setBlendMode(View::BlendMode::TRANSLUCENT);
            mOverlayView->setVisibleLayers(0xff, 0x1 | WindowLayer::kDirectLayer);
        }
        mRenderer->render(mOverlayView);
        captureIfRequested();
        Viewport const& vp = mView->getViewport();
        mHost->frameRendered(*mEngine, *mRenderer, int(vp.width), int(vp.height));
        mRenderer->endFrame();
    }
    if (mOptions.quitAfterScreenshot && !mOptions.screenshotPath.empty() &&
        mShotsWritten.load() >= int(mOptions.screenshotAt.size()))
        mQuit = true;
    return rendered;
}

namespace {
struct Capture {
    std::atomic<int>* written;
    Rasterizer* raster;
    std::string path;
    int w, h;
    bool flip;
};
} // namespace

void Shell::captureIfRequested() {
    if (mOptions.screenshotPath.empty() || mShotIndex >= mOptions.screenshotAt.size() ||
        mTime < mOptions.screenshotAt[mShotIndex])
        return;
    std::string path = mOptions.screenshotPath;
    if (mOptions.screenshotAt.size() > 1) {
        size_t dot = path.rfind('.');
        std::string suffix = "_" + std::to_string(mShotIndex + 1);
        path = dot == std::string::npos ? path + suffix : path.substr(0, dot) + suffix + path.substr(dot);
    }
    ++mShotIndex;
    Viewport const& vp = mView->getViewport();
    int w = int(vp.width), h = int(vp.height);
    size_t size = size_t(w) * h * 4;
    auto* buf = static_cast<uint8_t*>(std::malloc(size));
    // Filament hands rows back top-down on every backend
    auto* cap = new Capture{ &mShotsWritten, mRaster.get(), path, w, h, false };
    mRenderer->readPixels(0, 0, uint32_t(w), uint32_t(h),
        Texture::PixelBufferDescriptor(buf, size, Texture::Format::RGBA, Texture::Type::UBYTE, 1, 0, 0, 0,
            [](void* buffer, size_t, void* user) {
                auto* c = static_cast<Capture*>(user);
                auto* px = static_cast<uint8_t*>(buffer);
                if (c->flip) {
                    size_t row = size_t(c->w) * 4;
                    std::vector<uint8_t> tmp(row);
                    for (int y = 0; y < c->h / 2; ++y) {
                        uint8_t* a = px + size_t(y) * row;
                        uint8_t* b = px + size_t(c->h - 1 - y) * row;
                        std::memcpy(tmp.data(), a, row);
                        std::memcpy(a, b, row);
                        std::memcpy(b, tmp.data(), row);
                    }
                }
                bool ok = c->raster->writePng(c->path, c->w, c->h, px);
                std::printf("screenshot %s: %s\n", ok ? "written" : "FAILED", c->path.c_str());
                c->written->fetch_add(1);
                std::free(buffer);
                delete c;
            },
            cap));
}

void Shell::shutdown() {
    if (!mEngine) return;
    mEngine->flushAndWait();
    mWindows.destroy(*mGfx);
    mBackend.reset();   // frees client textures: before Gfx and the engine go
    mDock.destroy(*mGfx);
    mTopBar.destroy(*mGfx);
    mMenu.destroy(*mGfx);
    mBackground.destroy(*mGfx);
    mScene->setSkybox(nullptr);
    mScene->setIndirectLight(nullptr);
    mEnv.destroy(*mGfx);
    mGfx.reset();
    mEngine->destroy(mColorGrading);
    mEngine->destroyCameraComponent(mCameraEntity);
    utils::EntityManager::get().destroy(mCameraEntity);
    mEngine->destroy(mView);
    mEngine->destroy(mOverlayView);
    mEngine->destroy(mOverlayScene);
    mEngine->destroy(mScene);
    mEngine->destroy(mRenderer);
    mEngine->destroy(mSwapChain);
    Engine::destroy(&mEngine);
}

} // namespace fd
