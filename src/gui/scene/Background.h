#pragma once

#include "scene/Gfx.h"
#include "scene/Screen.h"
#include "scene/Theme.h"

#include <vector>

namespace fd {

// How far the landscape is pushed back (scaled about the camera). Distances used for fog and
// shadows must be multiplied by this.
constexpr float kDepthScale = 3.5f;

// The "wallpaper". Each theme has its own landscape:
//  - light: under water on a sunny day: sandy dunes with caustics, air bubbles rising;
//  - dark: a retrowave night drive: a flat neon grid road scrolling towards the viewer
//    forever, low-poly wireframe mountains streaming past on both sides.
// Both react to the pointer with a gentle parallax.
class Background {
public:
    void create(Gfx& gfx, Theme const& theme, Bitmap const& sand);
    void setTheme(Theme const& theme);
    void update(Gfx& gfx, float t, float dt, float2 pointer /* -1..1 */, Screen const& screen);
    void destroy(Gfx& gfx);

private:
    struct Bubble {
        Entity entity;
        filament::MaterialInstance* mi = nullptr;
        float3 pos;             // root-local
        float radius, speed, wobble, phase;
        float ground;           // sand height it starts from
    };
    struct Mountain {
        Entity entity;
        float3 base;            // root-local; z advances with the road
    };
    Gfx* mGfx = nullptr;
    Entity mRoot;
    // light: sea floor + bubbles
    Entity mSeaGroup;
    Mesh mDunes;
    filament::MaterialInstance* mDunesMi = nullptr;
    filament::Texture* mSandTex = nullptr;
    std::vector<Bubble> mBubbles;
    Mesh mSurface;
    filament::MaterialInstance* mSurfaceMi = nullptr;
    // dark: road + mountains
    Entity mRoadGroup;
    Mesh mRoad;
    filament::MaterialInstance* mRoadMi = nullptr;
    std::vector<Mesh> mMountainMeshes;
    filament::MaterialInstance* mMountainMi = nullptr;
    std::vector<Mountain> mMountains;
    float mRoadOffset = 0.0f;
    float mRoadSpeed = 0.0f;
    float mPitch = 0.0f;
    bool mSea = true;
    float2 mParallax{ 0.0f };
};

} // namespace fd
