#pragma once
#include "shell/Settings.h"

#include "scene/Gfx.h"
#include "scene/Label.h"
#include "scene/Screen.h"
#include "scene/Theme.h"
#include "util/Anim.h"
#include "wm/WindowManager.h"

#include <map>

namespace fd {

class ClientBackend;
class Dock;

// Visual representation of every toplevel. Reconciles against the WindowManager each
// frame: new windows grow out of their app's cube, removed ones shrink back into it,
// minimized ones fly to the dock, and workspaces slide sideways.
class WindowLayer {
public:
    enum class Part { None, Content, Title, Close, Minimize, Zoom, Edge };
    enum Edge { Left = 1, Right = 2, Top = 4, Bottom = 8 };
    struct Hit {
        WindowId id = kNoWindow;
        Part part = Part::None;
        int edges = 0;
    };
    static constexpr float kTitleH = 32.0f;

    void create(Gfx& gfx, Theme const& theme, ClientBackend* backend, Settings const& settings);
    void setTheme(Theme const& theme);
    void update(Gfx& gfx, float t, float dt, WindowManager const& wm, Screen const& screen, Dock const& dock);
    void destroy(Gfx& gfx);

    Hit hitTest(float x, float y, WindowManager const& wm) const;
    // A fullscreen window that has settled on top of the current desktop: nothing else is
    // visible, so the shell can stop drawing everything but its pixels.
    WindowId directWindow(WindowManager const& wm) const;
    // Slide a fullscreen window's title strip in from the top edge (pointer at the top).
    void setReveal(bool on) { mReveal = on; }
    bool revealShown() const { return mRevealAmount > 0.5f; }
    static constexpr uint8_t kDirectLayer = 0x2;   // overlay layer drawn in direct mode
    void setInteractive(WindowId id) { mInteractive = id; }   // visuals track the WM rect exactly
    void setHover(Hit const& h) { mHover = h; }
    float scroll() const { return mScroll.value; }   // desktops slid by (0 = the first, 1 = the second ...)

private:
    enum class Phase { Opening, Live, Closing, Minimizing, Minimized, Restoring };
    struct View {
        WindowId id = kNoWindow;
        std::string appId;
        Entity root, slab, shadow;
        Entity content, occluder;            // overlay view: the client's pixels, the slab's depth
        filament::MaterialInstance* miContent = nullptr;
        filament::Texture* panel = nullptr;
        unsigned revision = 0;
        float panelW = 0, panelH = 0, panelDpr = 0;
        filament::Texture* boundTex = nullptr;
        Spring chrome{ 1, 220, 30 };         // 1 = decorated, 0 = fullscreen (no title bar)
        Entity strip;                        // fullscreen: revealed title strip (overlay)
        filament::MaterialInstance* miStrip = nullptr;
        filament::Texture* stripTex = nullptr;
        int stripW = 0;
        bool stripDark = false, stripShown = false, direct = false;
        std::string stripTitle;
        Entity buttons[3];
        filament::MaterialInstance* miBtn[3] = {};
        Label glyphs[3];
        ExtrudedRoundedRect box;
        filament::MaterialInstance *miSlab = nullptr, *miShadow = nullptr;
        Label title;
        Spring x{ 0, 260, 30 }, y{ 0, 260, 30 }, w{ 0, 260, 30 }, h{ 0, 260, 30 };
        Spring z{ 0, 160, 24 };
        Spring focus{ 0, 160, 24 };
        Spring tiltX{ 0, 120, 12 }, tiltY{ 0, 120, 12 };
        Spring glyphAlpha{ 0, 300, 30 };
        Phase phase = Phase::Opening;
        float p = 0;                 // presence 0..1
        float2 anchor{};             // where it grows from / shrinks to (screen points)
        float lastX = 0, lastY = 0;
        int workspace = 0;
        bool visible = true;
        // carried to the desktop being switched to: it stays put on screen while the desktops
        // slide past behind it
        bool pinned = false;
        filament::MaterialInstance* miDepth = nullptr;
    };

    View& createView(Gfx& gfx, Window const& w, Dock const& dock);
    void destroyView(Gfx& gfx, View& v);
    Rect visualRect(View const& v) const;
    float slotOffset(View const& v) const;   // where its desktop is on screen (points)

    Theme mTheme;
    Settings const* mSettings = nullptr;
    ClientBackend* mBackend = nullptr;
    std::map<WindowId, View> mViews;
    Spring mScroll{ 0, 140, 22 };
    WindowId mInteractive = kNoWindow;
    Hit mHover;
    bool mReveal = false;
    Spring mRevealSpring{ 0, 300, 34 };
    float mRevealAmount = 0.0f;
    Screen mScreen;
};

} // namespace fd
