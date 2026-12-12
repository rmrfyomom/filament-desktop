#pragma once

#include "scene/Gfx.h"
#include "scene/Screen.h"
#include "scene/Theme.h"

#include <filament/View.h>

#include <vector>

namespace filament { class Camera; class IndirectLight; class Renderer; class RenderTarget; class Scene; class Skybox; }

namespace fd {

// How far the landscape is pushed back (scaled about the camera). Distances used for fog and
// shadows must be multiplied by this.
constexpr float kDepthScale = 3.5f;

// The "wallpaper". Each theme has its own landscape:
//  - light: under water on a sunny day: sandy dunes with caustics, air bubbles rising;
//  - dark: a sunset in the desert: dunes drawn as contour lines under a striped sun setting
//    on the horizon, stars above (the glow around the sun is in the sky, see Environment).
// The landscapes react to the pointer with a gentle parallax; the sun and the stars stay put.
class Background {
public:
    void create(Gfx& gfx, Theme const& theme, Bitmap const& sand, Bitmap const& sunsetSky);
    void setTheme(Theme const& theme);
    // desktop: which desktop is on screen (fractional while sliding between them); the camera
    // moves sideways with it, so the landscape shifts the other way, the near parts most
    void update(Gfx& gfx, float t, float dt, float2 pointer /* -1..1 */, Screen const& screen, float desktop = 0.0f);
    void destroy(Gfx& gfx);

    // The bubbles reflect the real surroundings: the sea floor, the water surface and the sky
    // above it (sun and light rays) rendered into a cube map from where they rise. Done once
    // per theme, inside a frame, before the main view (call after update()).
    bool wantsEnvironmentCapture() const { return mSea && mCaptureDirty; }
    // (with the scene's sky, ambient light and sun: they are rebuilt with each theme)
    void captureEnvironment(filament::Renderer& renderer, filament::Skybox* sky, filament::IndirectLight* ibl, Entity sun,
                            filament::View::FogOptions const& fog);
    void releaseEnvironment();   // before the scene's sky, ambient light and sun are destroyed

private:
    struct Bubble {
        Entity entity;
        filament::MaterialInstance* mi = nullptr;
        float3 pos;             // root-local
        float radius, speed, wobble, phase;
        float ground;           // sand height it starts from
    };
    Gfx* mGfx = nullptr;
    Entity mRoot;
    // light: sea floor + bubbles
    Entity mSeaGroup;
    Mesh mDunes;
    filament::MaterialInstance* mDunesMi = nullptr;
    filament::Texture* mSandTex = nullptr;
    std::vector<Bubble> mBubbles;
    // what the bubbles reflect (see captureEnvironment)
    filament::Scene* mCaptureScene = nullptr;
    filament::Texture *mEnvCube = nullptr, *mCaptureDepth = nullptr;
    filament::RenderTarget* mCaptureTarget[6] = {};
    filament::View* mCaptureView[6] = {};
    filament::Camera* mCaptureCamera[6] = {};
    Entity mCaptureCameraEntity[6];
    bool mCaptureDirty = true;
    Entity mCaptureSun;
    Mesh mSurface;
    filament::MaterialInstance* mSurfaceMi = nullptr;
    // dark: the dunes, and the sun and stars in front of the sky
    Entity mSunsetGroup;
    Mesh mSunsetDunes;
    filament::MaterialInstance* mSunsetMi = nullptr;
    Entity mGlow, mSun, mStars;
    Mesh mSkyQuad, mStarMesh;   // a unit quad for the glow and the sun, placed by their transforms
    filament::MaterialInstance* mGlowMi = nullptr;
    filament::MaterialInstance* mSunMi = nullptr;
    filament::MaterialInstance* mStarMi = nullptr;
    filament::Texture* mGlowTex = nullptr;
    filament::Texture* mRollTex = nullptr;   // the rolling sand's heights
    float mStarAspect = 0.0f;   // the screen shape the star mesh was laid out for
    Theme::Sunset mSunset;
    double mTravel = 0.0;       // how far the sand has rolled
    float mPitch = 0.0f;
    bool mSea = true;
    float2 mParallax{ 0.0f };
};

} // namespace fd
