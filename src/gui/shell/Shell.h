#pragma once

#include "shell/ClientBackend.h"
#include "shell/Host.h"
#include "shell/Input.h"
#include "shell/Rasterizer.h"
#include "scene/Background.h"
#include "scene/Dock.h"
#include "scene/Environment.h"
#include "scene/Gfx.h"
#include "scene/MenuPanel.h"
#include "scene/Screen.h"
#include "scene/Theme.h"
#include "scene/TopBar.h"
#include "scene/WindowLayer.h"
#include "wm/WindowManager.h"

#include <filament/ToneMapper.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace filament {
class Camera; class ColorGrading; class Engine; class Renderer; class Scene; class SwapChain; class View;
}

namespace fd {

struct ShellOptions {
    std::string screenshotPath;   // PNG path; with several times, "_N" is inserted before .png
    std::vector<float> screenshotAt{ 4.0f };
    bool quitAfterScreenshot = false;
    bool autoplay = false;        // scripted demo: opens a few apps by itself
    std::vector<std::string> launch;   // apps to start right away: "id" or "id:fullscreen"
};

// The desktop shell: owns the renderer, the window manager, the client backend and the
// scene parts, and routes input to them. It knows nothing about the platform: a Host gives
// it a swap chain, an output, a rasterizer, a client backend and the dock's apps, and feeds
// it input through the methods below (positions in output points, before the UI scale).
class Shell {
public:
    bool init(Host& host, ShellOptions const& options);
    void outputChanged();                       // the host's output size or density changed
    void pointerMotion(float x, float y);
    void pointerButton(uint32_t button, bool pressed, uint32_t mods = 0);   // evdev button codes
    void pointerAxis(float dx, float dy);       // scroll, in points
    void pointerLeave();                        // left the output (host window lost the pointer)
    void key(KeyEvent const& k);
    bool frame(float dt);
    void setQualityLevel(int level);
    bool directMode() const { return mDirect; }
    void shutdown();
    bool quitRequested() const { return mQuit; }
    bool fullscreenOnTop() const;   // the current desktop's top window is fullscreen

private:
    enum class Drag { None, Move, Resize };

    void setupView();
    void applyFog();
    void setTheme(Theme const& theme);   // live switch: regenerates lighting, recolours everything
    void resize();
    void setUiScale(float target);
    void updateWorkArea();
    void onPointerMove(float x, float y);               // in desktop points (after the UI scale)
    void onPointerDown(float x, float y, int clicks, uint32_t mods = 0);
    void onPointerUp();
    bool onShortcut(KeyEvent const& k);                 // true if the shell used the key
    void forwardPointer(float x, float y);              // enter / motion / leave for clients
    bool contentPoint(WindowId id, float x, float y, float& sx, float& sy) const;
    void activateApp(int dockIndex);
    void updateCursor(WindowLayer::Hit const& h);
    // menus: the menu bar's drop-downs (owner = its Menu index) and the settings (kSettingsMenu)
    static constexpr int kSettingsMenu = 100;
    std::vector<MenuItem> menuItems(int owner) const;
    void openMenu(int owner);
    void runMenuItem(MenuItem const& item, int part);
    void sendKeys(WindowId id, std::vector<uint32_t> const& codes);   // press in order, release in reverse
    void applyRenderSettings();
    void carryToWorkspace(WindowId id, int ws);   // moves the window there and follows it
    void buildAutoplay();
    void runAutoplay();
    void captureIfRequested();
    std::string clockString() const;

    // host + renderer
    Host* mHost = nullptr;
    filament::Engine* mEngine = nullptr;
    filament::SwapChain* mSwapChain = nullptr;
    filament::Renderer* mRenderer = nullptr;
    filament::Scene* mScene = nullptr;
    filament::View* mView = nullptr;
    filament::Camera* mCamera = nullptr;
    filament::ColorGrading* mColorGrading = nullptr;
    // Window content is drawn by a second view over the finished frame: native resolution, no
    // post-processing, so client pixels reach the screen untouched.
    filament::Scene* mOverlayScene = nullptr;
    filament::View* mOverlayView = nullptr;
    // Direct mode: a fullscreen window covers everything, so only its pixels are drawn and
    // the rest of the desktop (3D scene, dock, menu bar, background animation) is idle.
    bool mDirect = false;
    double mPerfGpuMs = 0;
    int mPerfGpuFrames = 0, mPerfDirectFrames = 0;
    filament::PBRNeutralToneMapper mToneMapper;
    Entity mCameraEntity;

    std::unique_ptr<Rasterizer> mRaster;
    std::unique_ptr<Gfx> mGfx;
    Theme mTheme = Theme::light();
    Screen mScreen;

    // desktop
    WindowManager mWm;
    std::unique_ptr<ClientBackend> mBackend;
    std::vector<AppInfo> mApps;
    Environment mEnv;
    Background mBackground;
    Dock mDock;
    TopBar mTopBar;
    WindowLayer mWindows;
    MenuPanel mMenu;
    struct Settings {
        bool msaa = false, fxaa = false, fps = false;
    } mSettings;
    int mFpsFrames = 0;
    double mFpsTime = 0;
    int mFpsShown = 0;

    // UI scale (the settings menu): the desktop is laid out in points / scale
    Spring mUiScale{ 1.0f, 180.0f, 26.0f };
    int mPixelW = 0, mPixelH = 0;

    // input state
    float mPointerX = -1, mPointerY = -1;
    Drag mDrag = Drag::None;
    WindowId mDragWindow = kNoWindow;
    float mGrabX = 0, mGrabY = 0;
    float mGrabStartX = 0, mGrabStartY = 0;   // autoplay drag origin
    Rect mResizeStart;
    Rect mMoveStart;            // where a moved window was when the drag began
    float mEdgeTime = 0;        // how long a dragged window has pushed against a screen edge
    bool mEdgeArmed = true;     // (after carrying it over, the pointer must leave the edge first)
    int mResizeEdges = 0;
    int mCursorIndex = -1;
    // clients: the surface under the pointer, the one holding an implicit grab (a button
    // pressed in it), keys the shell kept for itself, and click counting for double-clicks
    WindowId mPointerFocus = kNoWindow;
    WindowId mPointerGrab = kNoWindow;
    uint32_t mButtonsDown = 0;
    std::vector<uint32_t> mKeysTaken;
    double mLastClickTime = -1;
    float mLastClickX = 0, mLastClickY = 0;
    int mClicks = 0;

    // time + mock status
    double mTime = 0;
    int mBattery = 87;
    double mBatteryClock = 0;
    bool mCharging = false;

    ShellOptions mOptions;
    struct AutoStep { double at; std::function<void()> run; };
    std::vector<AutoStep> mAutoplay;
    size_t mAutoplayStep = 0;
    size_t mShotIndex = 0;
    std::atomic<int> mShotsWritten{ 0 };
    bool mQuit = false;
    double mPerfTime = 0, mLastTick = 0;
    uint32_t mLastGpuFrame = 0;
    int mPerfFrames = 0;
};


} // namespace fd
