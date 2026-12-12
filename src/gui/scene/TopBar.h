#pragma once

#include "scene/Gfx.h"
#include "scene/Label.h"
#include "scene/Screen.h"
#include "scene/Theme.h"
#include "util/Anim.h"

#include <string>
#include <vector>

namespace fd {

// The floating menu bar: a frosted glass slab with raised workspace pills on the left,
// the focused app's menus, and status items + clock on the right.
class TopBar {
public:
    struct State {
        int workspace = 0;
        int workspaceCount = 4;
        std::vector<int> windowsPerWorkspace;
        std::string appName;
        std::string clock;
        int battery = 87;
        bool charging = false;
        int fps = -1;                     // shown left of the status items when >= 0
        int openMenu = -1;                // Menu index whose drop-down is open (stays highlighted)
        int openStatus = -1;              // the same for a Status item (settings)
    };
    struct Hit {
        enum Kind { None, Bar, Workspace, Menu, Status } kind = None;
        static constexpr int kThemeToggle = 5;   // Status index of the light/dark switch
        static constexpr int kSettings = 6;      // ... and of the settings menu
        int index = -1;
    };

    void create(Gfx& gfx, Theme const& theme, Screen const& screen);
    void setTheme(Theme const& theme);
    void update(Gfx& gfx, float t, float dt, Screen const& screen, State const& state);
    void destroy(Gfx& gfx);

    void setPointer(float x, float y) { mPointerX = x; mPointerY = y; }
    void press(Hit const& h);           // visual feedback for a click
    Hit hitTest(float x, float y) const;
    float bottom() const;               // lowest point of the bar (top of the work area)
    float2 workspaceCenter(int i) const { return { mPills[size_t(i)].x, 22.0f }; }
    float2 statusCenter(int i) const { return { mStatus[size_t(i)].x, 22.0f }; }
    // where a drop-down opens: under the item, at its left edge (Menu) or right edge (Status)
    float2 menuAnchor(int i) const { return { mMenus[size_t(i)].x - mMenus[size_t(i)].w * 0.5f - 7.0f, bottom() + 4.0f }; }
    float2 statusAnchor(int i) const { return { mStatus[size_t(i)].x + mStatus[size_t(i)].w * 0.5f + 7.0f, bottom() + 4.0f }; }

private:
    struct Item {                        // something laid out horizontally in the bar
        Label label;
        Label extra;                     // optional second label (battery percentage)
        float x = 0, w = 0;              // layout (points)
        Hit::Kind kind = Hit::Menu;
        int index = 0;
    };
    struct Pill {
        Entity entity;
        filament::MaterialInstance* mi = nullptr;
        Label number;
        Tween active{ 0.0f, 0.75f };   // 0..1 selected; drives width and the pill (easeOutExpo)
        Spring press{ 0.0f, 400.0f, 18.0f };
        float x = 0;
    };

    void placeLabel(Gfx& gfx, Label& l, float cx, float cy, float z, Screen const& s);
    void flatRect(Gfx& gfx, utils::Entity e, filament::MaterialInstance* mi, float3 centre, float w, float h,
                  float unitsPerPt, float3 color, float opacity);

    Theme mTheme;
    RoundedBox mBarBox;
    Entity mBar, mBarShadow, mHighlight;
    filament::MaterialInstance *miBar = nullptr, *miShadow = nullptr, *miHighlight = nullptr;
    Label mLogo, mFps;
    std::vector<Pill> mPills;
    std::vector<Item> mMenus;    // app name + menu titles
    std::vector<Item> mStatus;   // right side, laid out right to left
    Spring mHiX{ 0.0f, 400.0f, 36.0f }, mHiW{ 0.0f, 400.0f, 36.0f }, mHiA{ 0.0f, 300.0f, 30.0f };
    float mPointerX = -1, mPointerY = -1;
    float mWidthPt = 0;
    Screen mScreen;
    float mPillsEnd = 0;
};

} // namespace fd
