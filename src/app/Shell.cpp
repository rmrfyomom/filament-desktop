#include "app/Shell.h"

#include "compositor/MockBackend.h"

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
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

using namespace filament;

namespace fd {

// PBR Neutral keeps UI colours faithful; the scene's light levels are tuned for exposure ~1.
constexpr float kExposure = 1.15f;

std::vector<AppInfo> mockApps() {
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

bool Shell::init(SDL_Window* window, void* nativeLayer, ShellOptions const& options) {
    mWindow = window;
    mOptions = options;

    mEngine = Engine::create(Engine::Backend::METAL);
    if (!mEngine) return false;
    uint64_t flags = options.screenshotPath.empty() ? 0 : SwapChain::CONFIG_READABLE;
    mSwapChain = mEngine->createSwapChain(nativeLayer, flags);
    mRenderer = mEngine->createRenderer();
    mScene = mEngine->createScene();
    mView = mEngine->createView();
    mCameraEntity = utils::EntityManager::get().create();
    mCamera = mEngine->createCamera(mCameraEntity);
    mView->setScene(mScene);
    mView->setCamera(mCamera);

    char const* base = SDL_GetBasePath();
    std::string resources = base ? base : ".";
    mRaster = createPlatformRasterizer();
    mGfx = std::make_unique<Gfx>(*mEngine, *mScene, resources, *mRaster);
    mOverlayScene = mEngine->createScene();
    mOverlayView = mEngine->createView();
    mOverlayView->setScene(mOverlayScene);
    mOverlayView->setCamera(mCamera);
    mOverlayView->setPostProcessingEnabled(false);
    mOverlayView->setShadowingEnabled(false);
    mOverlayView->setBlendMode(View::BlendMode::TRANSLUCENT);
    mGfx->setOverlayScene(mOverlayScene);

    if (getenv("FD_DARK")) mTheme = Theme::dark();   // start in the dark theme
    setupView();
    resize();

    mBackend = std::make_unique<MockBackend>(mWm, *mGfx, *mRaster, resources);
    mBackend->setPreferDark(mTheme.kind == Theme::Kind::Dark);
    mWm.setHooks({
        // clients get the content area: the title bar is drawn by us (server-side decoration)
        .configure = [this](WindowId id, float w, float h) {
            Window const* win = mWm.find(id);
            float title = win && win->fullscreen ? 0.0f : WindowLayer::kTitleH;   // fullscreen: no decorations
            mBackend->configure(id, w, std::max(h - title, 1.0f));
        },
        .activated = [this](WindowId id, bool a) { mBackend->setActivated(id, a); },
        .requestClose = [this](WindowId id) { mBackend->requestClose(id); },
    });

    mApps = mockApps();
    for (auto& app : mApps)
        if (!app.iconPath.empty() && app.iconPath[0] != '/' && app.iconPath[0] != '@')
            app.iconPath = resources + "/" + app.iconPath;
    mEnv.create(*mGfx, mTheme);
    mScene->setIndirectLight(mEnv.indirectLight());
    mScene->setSkybox(mEnv.skybox());
    mBackground.create(*mGfx, mTheme, mRaster->image(resources + "/textures/sand.jpg", 1024));
    mDock.create(*mGfx, mTheme, mApps, mScreen);
    mTopBar.create(*mGfx, mTheme, mScreen);
    mWindows.create(*mGfx, mTheme, mBackend.get());
    updateWorkArea();
    if (options.autoplay) buildAutoplay();
    for (std::string const& spec : options.launch) {
        // "id" or "id:fullscreen": the second form is an app that asks for fullscreen itself
        std::string id = spec.substr(0, spec.find(':'));
        for (AppInfo app : mApps) {
            if (app.id != id) continue;
            app.fullscreen = spec.find(":fullscreen") != std::string::npos;
            mBackend->launch(app);
        }
    }

    SDL_SystemCursor ids[] = { SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_EW_RESIZE,
                               SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_NWSE_RESIZE, SDL_SYSTEM_CURSOR_NESW_RESIZE,
                               SDL_SYSTEM_CURSOR_MOVE, SDL_SYSTEM_CURSOR_DEFAULT };
    for (int i = 0; i < 8; ++i) mCursors[i] = SDL_CreateSystemCursor(ids[i]);
    return true;
}

void Shell::applyFog() {
    View::FogOptions fog;
    fog.enabled = true;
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
    mTheme = theme;
    mBackend->setPreferDark(theme.kind == Theme::Kind::Dark);   // clients follow the colour scheme
    // Sky, reflections and the sun are baked from the theme: rebuild them.
    mScene->setSkybox(nullptr);
    mScene->setIndirectLight(nullptr);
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
    // No MSAA / FXAA: edges are left to the display's density (plus the supersampling below
    // on low-DPI screens).
    v.setAntiAliasing(View::AntiAliasing::NONE);
    v.setMultiSampleAntiAliasingOptions({ .enabled = false });

    View::AmbientOcclusionOptions ao;
    ao.enabled = true;
    ao.radius = 1.2f;
    ao.intensity = 0.8f;
    ao.power = 1.2f;
    ao.quality = View::QualityLevel::MEDIUM;
    v.setAmbientOcclusionOptions(ao);

    View::BloomOptions bloom;
    bloom.enabled = true;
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

void Shell::resize() {
    int pw = 0, ph = 0, lw = 0, lh = 0;
    SDL_GetWindowSizeInPixels(mWindow, &pw, &ph);
    SDL_GetWindowSize(mWindow, &lw, &lh);
    float dpr = lw > 0 ? float(pw) / float(lw) : 1.0f;
    float s = mUiScale.value;
    mScreen.update(float(lw) / s, float(lh) / s, dpr * s);
    // rasterize text for where the scale is heading, not every animation step
    mScreen.dpr = dpr * mUiScale.target;
    if (pw != mPixelW || ph != mPixelH) {
        mPixelW = pw;
        mPixelH = ph;
        mView->setViewport({ 0, 0, uint32_t(pw), uint32_t(ph) });
        mOverlayView->setViewport({ 0, 0, uint32_t(pw), uint32_t(ph) });
        // Full-scene supersampling on low-density displays (Retina is already dense enough).
        View::DynamicResolutionOptions dr;
        dr.enabled = dpr < 1.5f;
        dr.minScale = dr.maxScale = { 1.5f, 1.5f };
        dr.homogeneousScaling = true;
        dr.quality = View::QualityLevel::HIGH;
        mView->setDynamicResolutionOptions(dr);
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
    float bottom = mDock.topY() - 4.0f;
    mWm.setWorkArea({ 12.0f, top, mScreen.wPt - 24.0f, std::max(bottom - top, 200.0f) });
    mWm.setOutput({ 0.0f, 0.0f, mScreen.wPt, mScreen.hPt });
}

bool Shell::fullscreenOnTop() const {
    WindowId top = mWm.topmostOn(mWm.workspace());
    Window const* w = top ? mWm.find(top) : nullptr;
    return w && w->fullscreen;
}

// ---- input ----------------------------------------------------------------------------------

void Shell::handleEvent(SDL_Event const& e) {
    switch (e.type) {
        case SDL_EVENT_QUIT: mQuit = true; break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESIZED: resize(); updateWorkArea(); break;
        case SDL_EVENT_MOUSE_MOTION: onPointerMove(e.motion.x / mUiScale.value, e.motion.y / mUiScale.value); break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.button == SDL_BUTTON_LEFT)
                onPointerDown(e.button.x / mUiScale.value, e.button.y / mUiScale.value, e.button.clicks);
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.button == SDL_BUTTON_LEFT) onPointerUp();
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            mDock.clearPointer();
            mTopBar.setPointer(-1, -1);
            break;
        case SDL_EVENT_KEY_DOWN: onKey(e.key); break;
        default: break;
    }
}

void Shell::onPointerMove(float x, float y) {
    mPointerX = x;
    mPointerY = y;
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
    if (overChrome || dh.item >= 0) updateCursor({});
    else updateCursor(wh);

    if (wh.id != kNoWindow && wh.part == WindowLayer::Part::Content) {
        Window const* w = mWm.find(wh.id);
        Rect r = w ? w->rect : Rect{};
        float title = w && w->fullscreen ? 0.0f : WindowLayer::kTitleH;
        mBackend->pointerMotion(wh.id, x - r.x, y - r.y - title);
    }
}

void Shell::onPointerDown(float x, float y, int clicks) {
    bool fsTop = fullscreenOnTop();   // menu bar and dock are covered by a fullscreen window
    // 1. menu bar
    TopBar::Hit th = fsTop ? TopBar::Hit{} : mTopBar.hitTest(x, y);
    if (th.kind != TopBar::Hit::None) {
        mTopBar.press(th);
        if (th.kind == TopBar::Hit::Workspace) mWm.switchWorkspace(th.index);
        if (th.kind == TopBar::Hit::Status && th.index == TopBar::Hit::kThemeToggle)
            setTheme(mTheme.kind == Theme::Kind::Dark ? Theme::light() : Theme::dark());
        return;
    }
    // 2. dock + corner cube
    Dock::Hit dh = fsTop ? Dock::Hit{} : mDock.hitTest(x, y);
    if (dh.item >= 0) {
        if (SDL_GetModState() & SDL_KMOD_ALT) {
            // ⌥-click: start a new window of the app fullscreen, as a game would
            AppInfo app = mApps[size_t(dh.item)];
            app.fullscreen = true;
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
            case WindowLayer::Part::Zoom: mWm.toggleFullscreen(wh.id); break;   // green: fullscreen
            case WindowLayer::Part::Title:
                mWm.focus(wh.id);
                if (clicks >= 2) {
                    mWm.toggleMaximized(wh.id);   // double-click the title bar: fill the work area
                } else if (!w->fullscreen) {
                    mDrag = Drag::Move;
                    mDragWindow = wh.id;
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
                mBackend->pointerButton(wh.id, 0x110 /* BTN_LEFT */, true);
                break;
            default: break;
        }
        return;
    }
    // 4. bare desktop: nothing focused
    mWm.clearFocus();
}

void Shell::onPointerUp() {
    if (mDrag == Drag::None && mWm.focused() != kNoWindow)
        mBackend->pointerButton(mWm.focused(), 0x110, false);
    mDrag = Drag::None;
    mDragWindow = kNoWindow;
    mWindows.setInteractive(kNoWindow);
}

void Shell::onKey(SDL_KeyboardEvent const& k) {
    bool cmd = k.mod & SDL_KMOD_GUI;
    bool ctrl = k.mod & SDL_KMOD_CTRL;
    WindowId f = mWm.focused();
    if (cmd && (k.key == SDLK_EQUALS || k.key == SDLK_PLUS || k.key == SDLK_KP_PLUS)) {
        setUiScale(mUiScale.target + 0.1f);
    } else if (cmd && (k.key == SDLK_MINUS || k.key == SDLK_KP_MINUS)) {
        setUiScale(mUiScale.target - 0.1f);
    } else if (cmd && (k.key == SDLK_0 || k.key == SDLK_KP_0)) {
        setUiScale(1.0f);
    } else if (cmd && k.key == SDLK_N) {
        int i = mDock.indexOf(mWm.focusedApp());
        mBackend->launch(i >= 0 ? mApps[size_t(i)] : mApps[0]);
    } else if (cmd && k.key == SDLK_W && f) {
        mWm.close(f);
    } else if (cmd && k.key == SDLK_M && f) {
        mWm.setMinimized(f, true);
    } else if (cmd && ctrl && k.key == SDLK_F && f) {
        mWm.toggleFullscreen(f);
    } else if (cmd && k.key == SDLK_F && f) {
        mWm.toggleMaximized(f);
    } else if (ctrl && (k.key == SDLK_LEFT || k.key == SDLK_RIGHT)) {
        int ws = mWm.workspace() + (k.key == SDLK_LEFT ? -1 : 1);
        if (k.mod & SDL_KMOD_SHIFT && f) mWm.moveToWorkspace(f, ws);
        mWm.switchWorkspace(ws);
        if (k.mod & SDL_KMOD_SHIFT && f) mWm.focus(f);
    } else if (ctrl && k.key >= SDLK_1 && k.key <= SDLK_4) {
        mWm.switchWorkspace(int(k.key - SDLK_1));
    } else if (cmd && k.key == SDLK_Q) {
        mQuit = true;
    } else if (f && !cmd) {
        mBackend->key(f, k.scancode, true);
    }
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
    if (c != mCursorIndex && mCursors[c]) {
        SDL_SetCursor(mCursors[c]);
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
    // minimize the focused window (Music) with its yellow button
    a.push_back({ 6.0, [=, this] {
        Rect r = mWm.find(mWm.focused())->rect;
        clickAt(r.x + 18.0f + 20.0f, r.y + 16.0f);
    } });
    // switch to desktop 2, open a browser there, come back, close the top window
    a.push_back({ 7.0, [=, this] { float2 p = mTopBar.workspaceCenter(1); clickAt(p.x, p.y); } });
    a.push_back({ 8.0, [=] { clickApp("chrome"); } });
    a.push_back({ 9.2, [=, this] { float2 p = mTopBar.workspaceCenter(0); clickAt(p.x, p.y); } });
    a.push_back({ 10.2, [=, this] {
        if (!mWm.focused()) return;
        Rect r = mWm.find(mWm.focused())->rect;
        clickAt(r.x + 18.0f, r.y + 16.0f);
    } });
    a.push_back({ 10.6, [=, this] { onPointerMove(mScreen.wPt * 0.5f, mScreen.hPt * 0.5f); } });
    // resize the focused window from its bottom-right corner, then maximize it with the green button
    a.push_back({ 11.0, [=, this] {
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
    // ⌘+ twice: zoom the whole desktop to 120%
    a.push_back({ 13.4, [=, this] {
        SDL_KeyboardEvent k{};
        k.mod = SDL_KMOD_GUI;
        k.key = SDLK_EQUALS;
        onKey(k);
        onKey(k);
    } });
    // double-click the title bar: maximize (fill the work area)
    a.push_back({ 12.6, [=, this] {
        Rect r = mWm.find(mWm.focused())->rect;
        onPointerMove(r.cx(), r.y + 16.0f);
        onPointerDown(r.cx(), r.y + 16.0f, 2);
        onPointerUp();
    } });
    // green button: fullscreen; then reveal the title strip at the top edge and leave again
    a.push_back({ 17.0, [=, this] {
        Rect r = mWm.find(mWm.focused())->rect;
        clickAt(r.x + 18.0f + 40.0f, r.y + 16.0f);
    } });
    a.push_back({ 19.0, [=, this] { onPointerMove(mScreen.wPt * 0.5f, 1.0f); } });
    a.push_back({ 19.4, [=, this] { onPointerMove(mScreen.wPt * 0.5f, 14.0f); } });
    a.push_back({ 20.5, [=, this] { clickAt(18.0f + 40.0f, 16.0f); } });
    // steps run in time order whatever order they were listed in
    std::stable_sort(a.begin(), a.end(), [](auto const& x, auto const& y) { return x.at < y.at; });
}

void Shell::runAutoplay() {
    while (mAutoplayStep < mAutoplay.size() && mTime >= mAutoplay[mAutoplayStep].at) mAutoplay[mAutoplayStep++].run();
}

void Shell::frame(float dt) {
    mTime += dt;
    // light perf log for development (FD_PERF=1)
    mPerfTime += dt;
    if (mPerfTime >= 5.0 && getenv("FD_PERF")) {
        std::printf("perf: %.1f fps (%.2f ms/frame), GPU %.2f ms/frame, %d%% direct\n", mPerfFrames / mPerfTime,
                    mPerfTime * 1000.0 / mPerfFrames, mPerfGpuFrames ? mPerfGpuMs / mPerfGpuFrames : 0.0,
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
        if (!info.empty() && info[0].gpuFrameDuration > 0) {
            mPerfGpuMs += double(info[0].gpuFrameDuration) * 1e-6;
            ++mPerfGpuFrames;
        }
    }
    if (mOptions.autoplay) runAutoplay();
    mBackend->setOutputScale(mScreen.dpr);
    mBackend->dispatch();
    if (!mUiScale.settled(1e-4f)) {
        mUiScale.update(dt);
        resize();
        updateWorkArea();
        mWm.fitToWorkArea();
    }
    updateWorkArea();

    // mock battery: drains slowly, charges back up from 20%
    mBatteryClock += dt;
    if (mBatteryClock > 45.0) {
        mBatteryClock = 0;
        mBattery += mCharging ? 3 : -1;
        if (mBattery <= 20) mCharging = true;
        if (mBattery >= 100) { mBattery = 100; mCharging = false; }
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
    ts.appName = fi >= 0 ? mApps[size_t(fi)].name : "Desktop";
    ts.clock = clockString();
    ts.battery = mBattery;
    ts.charging = mCharging;
    if (!mDirect) mTopBar.update(*mGfx, t, dt, mScreen, ts);

    mWindows.update(*mGfx, t, dt, mWm, mScreen, mDock);

    float2 p{ 0.0f };
    if (mPointerX >= 0) p = { mPointerX / mScreen.wPt * 2.0f - 1.0f, mPointerY / mScreen.hPt * 2.0f - 1.0f };
    if (!mDirect) mBackground.update(*mGfx, t, dt, p, mScreen);

    if (mRenderer->beginFrame(mSwapChain)) {
        ++mPerfFrames;
        if (mDirect) {
            // only the fullscreen window: the overlay view alone, opaque, its layer only
            mOverlayView->setBlendMode(View::BlendMode::OPAQUE);
            mOverlayView->setVisibleLayers(0xff, WindowLayer::kDirectLayer);
            ++mPerfDirectFrames;
        } else {
            mRenderer->render(mView);
            mOverlayView->setBlendMode(View::BlendMode::TRANSLUCENT);
            mOverlayView->setVisibleLayers(0xff, 0x1 | WindowLayer::kDirectLayer);
        }
        mRenderer->render(mOverlayView);
        captureIfRequested();
        mRenderer->endFrame();
    }
    if (mOptions.quitAfterScreenshot && !mOptions.screenshotPath.empty() &&
        mShotsWritten.load() >= int(mOptions.screenshotAt.size()))
        mQuit = true;
}

namespace {
struct Capture {
    std::atomic<int>* written;
    Rasterizer* raster;
    std::string path;
    int w, h;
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
    auto* cap = new Capture{ &mShotsWritten, mRaster.get(), path, w, h };
    mRenderer->readPixels(0, 0, uint32_t(w), uint32_t(h),
        Texture::PixelBufferDescriptor(buf, size, Texture::Format::RGBA, Texture::Type::UBYTE, 1, 0, 0, 0,
            [](void* buffer, size_t, void* user) {
                auto* c = static_cast<Capture*>(user);
                // the Metal backend hands rows back top-down already
                bool ok = c->raster->writePng(c->path, c->w, c->h, static_cast<uint8_t*>(buffer));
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
    for (auto* c : mCursors) if (c) SDL_DestroyCursor(c);
}

} // namespace fd
