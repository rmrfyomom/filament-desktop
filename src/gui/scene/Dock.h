#pragma once

#include "scene/Gfx.h"
#include "scene/Label.h"
#include "scene/Screen.h"
#include "scene/Theme.h"
#include "util/Anim.h"
#include "wm/Types.h"

#include <set>
#include <vector>

namespace fd {

// The dock: a thick frosted shelf with one glass cube per app. The cube of the focused app
// leaves its slot, jumps to the bottom-left corner, grows and keeps spinning there; when
// focus moves on it flies back. Icon art inside a cube is a billboard and always faces you.
class Dock {
public:
    struct State {
        std::set<std::string> running;
        std::string focusedApp;
    };
    struct Hit {
        int item = -1;
        bool corner = false;
        bool tray = false;
        bool any() const { return item >= 0 || tray; }
    };

    void create(Gfx& gfx, Theme const& theme, std::vector<AppInfo> const& apps, Screen const& screen);
    void setTheme(Theme const& theme);
    void update(Gfx& gfx, float t, float dt, Screen const& screen, State const& state);
    void destroy(Gfx& gfx);

    void setPointer(float x, float y);   // logical points
    void clearPointer() { mPointerInside = false; }
    Hit hitTest(float x, float y) const;
    void bounce(int item);

    int indexOf(std::string const& appId) const;
    AppInfo const& app(int i) const { return mItems[size_t(i)].app; }
    // Where a window of `appId` should grow from / shrink to (screen points).
    float2 anchorOf(std::string const& appId) const;
    float topY() const { return mTopY; }   // highest point of the dock (for the work area)

private:
    enum class Place { Dock, ToCorner, Corner, ToDock };
    struct Item {
        AppInfo app;
        Entity root, glass, sprite, dot;
        filament::MaterialInstance *miGlass = nullptr, *miSprite = nullptr, *miDot = nullptr;
        filament::Texture* icon = nullptr;
        Spring mag{ 1.0f, 300.0f, 30.0f };
        Spring lift{ 0.0f, 260.0f, 18.0f };
        Spring glow{ 0.0f, 120.0f, 20.0f };
        Spring hoverRot{ 0.0f, 120.0f, 14.0f };
        Spring dotScale{ 0.0f, 200.0f, 20.0f };
        float slotX = 0;             // layout centre (points)
        float slotWidth = 78;
        float sizePt = 58;           // current magnified size
        float spin = 0, spinVel = 0;
        Place place = Place::Dock;
        float flightT = 0;
        float3 flightFrom{};         // screen-space (x, y, z) at flight start
        float flightFromSize = 58;
        float3 cur{};                // current screen-space centre (x, y, z)
        float curSize = 58;
        float phase = 0;
        float lookX = 0, lookY = 0;  // smoothed lean towards the pointer
        float liquid = 0;            // 0..1 strength of the liquid edge stretch
    };

    float3 slotCenter(Item const& it) const;   // screen-space (x, y, z)
    float3 cornerCenter() const;
    void layout(float dt);

    std::vector<Item> mItems;
    Entity mShelf, mShelfShadow, mCornerShadow;
    RoundedBox mShelfBox;
    filament::MaterialInstance *miShelf = nullptr, *miShelfShadow = nullptr, *miCornerShadow = nullptr;
    Label mTooltip;
    // overlay view: depth-only stand-ins so window content stays hidden behind the dock
    filament::MaterialInstance* mDepthMi = nullptr;
    Entity mTooltipOccluder;
    bool mTooltipOccluderShown = false;
    Spring mTooltipAlpha{ 0.0f, 200.0f, 26.0f };
    Spring mShelfWidth{ 0.0f, 300.0f, 32.0f };
    int mTooltipItem = -1;
    bool mTooltipStale = false;
    Theme mTheme;
    Screen mScreen;
    float mPointerX = 0, mPointerY = 0;
    bool mPointerInside = false;
    bool mPointerKnown = false;
    int mHover = -1;
    float mTopY = 0;
    float mShelfLeft = 0, mShelfRight = 0;
    float mCornerShadowAlpha = 0.0f;
};

} // namespace fd
