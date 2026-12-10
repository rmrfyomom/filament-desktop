#pragma once

#include "compositor/ClientBackend.h"
#include "platform/Rasterizer.h"
#include "scene/Background.h"
#include "scene/Dock.h"
#include "scene/Environment.h"
#include "scene/Gfx.h"
#include "scene/Screen.h"
#include "scene/Theme.h"
#include "scene/TopBar.h"
#include "scene/WindowLayer.h"
#include "wm/WindowManager.h"

#include <SDL3/SDL.h>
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
// scene parts, and routes host input (SDL) to them. On Linux the host would be DRM/KMS or
// a nested Wayland/X11 window instead of an SDL window on macOS.
class Shell {
public:
    bool init(SDL_Window* window, void* nativeLayer, ShellOptions const& options);
    bool fullscreenOnTop() const;   // the current desktop's top window is fullscreen
    void handleEvent(SDL_Event const& e);
    void frame(float dt);
    void shutdown();
    bool quitRequested() const { return mQuit; }

private:
    enum class Drag { None, Move, Resize };

    void setupView();
    void applyFog();
    void setTheme(Theme const& theme);   // live switch: regenerates lighting, recolours everything
    void resize();
    void setUiScale(float target);
    void updateWorkArea();
    void onPointerMove(float x, float y);
    void onPointerDown(float x, float y, int clicks);
    void onPointerUp();
    void onKey(SDL_KeyboardEvent const& k);
    void activateApp(int dockIndex);
    void updateCursor(WindowLayer::Hit const& h);
    void buildAutoplay();
    void runAutoplay();
    void captureIfRequested();
    std::string clockString() const;

    // host + renderer
    SDL_Window* mWindow = nullptr;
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

    // UI scale (⌘+ / ⌘- / ⌘0): the desktop is laid out in points / scale
    Spring mUiScale{ 1.0f, 180.0f, 26.0f };
    int mPixelW = 0, mPixelH = 0;

    // input state
    float mPointerX = -1, mPointerY = -1;
    Drag mDrag = Drag::None;
    WindowId mDragWindow = kNoWindow;
    float mGrabX = 0, mGrabY = 0;
    float mGrabStartX = 0, mGrabStartY = 0;   // autoplay drag origin
    Rect mResizeStart;
    int mResizeEdges = 0;
    SDL_Cursor* mCursors[8] = {};
    int mCursorIndex = -1;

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
    double mPerfTime = 0;
    int mPerfFrames = 0;
};

std::vector<AppInfo> mockApps();

} // namespace fd
