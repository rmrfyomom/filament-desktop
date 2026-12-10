#pragma once

#include "scene/Gfx.h"
#include "scene/Screen.h"
#include "scene/Theme.h"

#include <vector>

namespace fd {

// How far the landscape is pushed back (scaled about the camera). Distances used for fog and
// shadows must be multiplied by this.
constexpr float kDepthScale = 3.5f;

// The "wallpaper": pastel dunes rolling to a hazy horizon with glossy shapes drifting above
// them. It reacts to the pointer with a gentle parallax.
class Background {
public:
    void create(Gfx& gfx, Theme const& theme);
    void setTheme(Theme const& theme);
    void update(Gfx& gfx, float t, float dt, float2 pointer /* -1..1 */, Screen const& screen);
    void destroy(Gfx& gfx);

private:
    struct Shape {
        Entity entity;
        filament::MaterialInstance* mi = nullptr;
        int color = 0;      // index into Theme::shapeColors
        enum Kind { Sphere, Torus, Cube, Pill } kind;
        float3 base;      // root-local position
        float3 scale;
        float3 spinAxis;
        float spinSpeed, bobAmp, bobFreq, phase;
    };
    Entity mRoot;
    Mesh mTerrain;
    filament::MaterialInstance* mTerrainMi = nullptr;
    std::vector<Shape> mShapes;
    float2 mParallax{ 0.0f };
};

} // namespace fd
