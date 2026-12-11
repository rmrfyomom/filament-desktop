#include "scene/Background.h"

#include "util/Anim.h"

#include <math/mat4.h>

#include <cmath>

using namespace filament;
using filament::math::mat4f;

namespace fd {
namespace {

float duneHeight(float x, float z) {
    // long, smooth swells only (no small ripples)
    float h = 1.8f * std::sin(x * 0.07f + z * 0.04f) + 1.1f * std::sin(x * 0.15f - z * 0.09f + 1.3f) +
              0.25f * std::sin(x * 0.26f + z * 0.17f + 0.7f);
    // dunes grow taller towards the horizon and flatten close to the viewer
    float far = clamp01(-z / 90.0f);
    return h * (0.45f + 0.9f * far) + far * 9.0f;
}

MeshData makeTerrain(int nx, int nz, float x0, float x1, float z0, float z1) {
    MeshData m;
    auto pos = [&](float x, float z) { return float3{ x, duneHeight(x, z), z }; };
    for (int j = 0; j <= nz; ++j) {
        float z = z0 + (z1 - z0) * j / nz;
        for (int i = 0; i <= nx; ++i) {
            float x = x0 + (x1 - x0) * i / nx;
            float3 p = pos(x, z);
            const float e = 0.15f;
            float3 dx = pos(x + e, z) - pos(x - e, z);
            float3 dz = pos(x, z + e) - pos(x, z - e);
            m.positions.push_back(p);
            m.normals.push_back(normalize(cross(dz, dx)));
            m.uvs.push_back({ float(i) / nx, float(j) / nz });
        }
    }
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            uint16_t a = j * (nx + 1) + i, b = a + 1, c = a + nx + 1, d = c + 1;
            m.indices.insert(m.indices.end(), { a, c, b, b, c, d });
        }
    return m;
}

// Flat ground plane for the road (grid lines come from the material).
MeshData makePlane(float x0, float x1, float z0, float z1, int nx, int nz) {
    MeshData m;
    for (int j = 0; j <= nz; ++j)
        for (int i = 0; i <= nx; ++i) {
            float x = x0 + (x1 - x0) * i / nx, z = z0 + (z1 - z0) * j / nz;
            m.positions.push_back({ x, 0.0f, z });
            m.normals.push_back({ 0, 1, 0 });
            m.uvs.push_back({ float(i) / nx, float(j) / nz });
        }
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            uint16_t a = uint16_t(j * (nx + 1) + i), b = a + 1, c = uint16_t(a + nx + 1), d = c + 1;
            m.indices.insert(m.indices.end(), { a, c, b, b, c, d });
        }
    return m;
}

// A low-poly mountain range, `width` wide (x from 0, rising away from the road) and `length`
// long (z), unindexed with barycentric uvs for the wireframe material. `side` mirrors it to
// the left of the road. Heights fall to zero at both ends so consecutive ranges read as
// separate peaks and can be streamed one after another.
MeshData makeMountains(float width, float length, int nx, int nz, float peak, float side, uint32_t seed) {
    auto rnd = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return float((seed >> 8) & 0xffff) / 65535.0f;
    };
    std::vector<float> h(size_t((nx + 1) * (nz + 1)));
    float2 peaks[3];
    for (auto& pk : peaks) pk = { 0.45f + rnd() * 0.45f, 0.2f + rnd() * 0.6f };
    for (int j = 0; j <= nz; ++j)
        for (int i = 0; i <= nx; ++i) {
            float u = float(i) / nx, v = float(j) / nz;
            float hh = 0.0f;
            for (auto const& pk : peaks) {
                float d = std::hypot((u - pk.x) * 1.6f, (v - pk.y) * 1.2f);
                hh = std::max(hh, std::max(0.0f, 1.0f - d * 1.9f));
            }
            hh = hh * (0.75f + 0.5f * rnd());                                  // jagged
            hh *= smoothstep(0.0f, 0.25f, u) * smoothstep(0.0f, 0.12f, v) * smoothstep(0.0f, 0.12f, 1.0f - v);
            h[size_t(j * (nx + 1) + i)] = hh * peak;
        }
    MeshData m;
    auto P = [&](int i, int j) {
        float x = float(i) / nx * width, z = -float(j) / nz * length;
        return float3{ x * side, h[size_t(j * (nx + 1) + i)], z };
    };
    auto tri = [&](float3 a, float3 b, float3 c) {
        if (side < 0) std::swap(b, c);   // keep the winding facing out after mirroring
        float3 n = normalize(cross(b - a, c - a));
        for (auto [p, uv] : { std::pair{ a, float2{ 1, 0 } }, std::pair{ b, float2{ 0, 1 } }, std::pair{ c, float2{ 0, 0 } } }) {
            m.positions.push_back(p);
            m.normals.push_back(n);
            m.uvs.push_back(uv);
            m.indices.push_back(uint16_t(m.indices.size()));
        }
    };
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            float3 a = P(i, j), b = P(i + 1, j), c = P(i, j + 1), d = P(i + 1, j + 1);
            if ((i + j) % 2) { tri(a, c, b); tri(b, c, d); }
            else { tri(a, c, d); tri(a, d, b); }
        }
    return m;
}

constexpr float kSurfaceY = 24.0f;                         // water surface, root-local (camera ~7)
constexpr float kRoadNear = 14.0f, kRoadFar = -260.0f;    // root-local z span of the scenery
constexpr float kRangeLength = 46.0f;                      // one mountain range along z
constexpr float kRangeSpacing = kRangeLength;              // ... back to back
constexpr float kRoadHalfWidth = 16.0f;                    // mountains start this far from the centre

} // namespace

void Background::create(Gfx& gfx, Theme const& th, Bitmap const& sand) {
    mGfx = &gfx;
    mRoot = gfx.createGroup();

    // ---- light: the sea floor and its bubbles
    mSeaGroup = gfx.createGroup(mRoot);
    mDunes = gfx.upload(makeTerrain(180, 100, -90.0f, 90.0f, -140.0f, 12.0f));
    mDunesMi = gfx.instance(Mat::Terrain);
    mDunesMi->setParameter("heightRange", float2{ -2.0f, 9.0f });
    mDunesMi->setParameter("gridCell", 3.0f);
    mDunesMi->setParameter("nearRange", float2{ -45.0f, 6.0f });
    mDunesMi->setParameter("gridOffset", float2(0.0f));
    // sea floor texture, tiled (mirrored, so the photo needs no seamless edges)
    mSandTex = sand.empty() ? nullptr : gfx.createTexture(sand);
    TextureSampler rep(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR,
                       TextureSampler::WrapMode::MIRRORED_REPEAT);
    rep.setAnisotropy(8.0f);
    mDunesMi->setParameter("sandTex", mSandTex ? mSandTex : gfx.whiteTexture(), rep);
    mDunesMi->setParameter("sandScale", 9.0f);
    mDunesMi->setParameter("sandFade", float2{ -95.0f, 6.0f });
    // No shadows on the sea floor: nothing visibly casts onto it (it sits far behind the UI),
    // and soft shadows over half the screen cost more than the rest of the background.
    gfx.createRenderable(mDunes, mDunesMi, { .castShadows = false, .receiveShadows = false }, mSeaGroup);

    // the water surface overhead
    mSurface = gfx.upload(makePlane(-300.0f, 300.0f, -320.0f, 60.0f, 40, 40));
    mSurfaceMi = gfx.instance(Mat::WaterSurface);
    mSurfaceMi->setParameter("fadeRange", float2{ 25.0f * kDepthScale, 170.0f * kDepthScale });
    Entity surf = gfx.createRenderable(mSurface, mSurfaceMi, { .priority = 1, .culling = false }, mSeaGroup);   // under all UI
    gfx.setTransform(surf, mat4f::translation(float3{ 0.0f, kSurfaceY, 0.0f }));

    float seed = 0.37f;
    auto rnd = [&]() { seed = std::fmod(seed * 9301.0f + 49297.0f, 233280.0f); return seed / 233280.0f; };
    for (int i = 0; i < 40; ++i) {
        Bubble b;
        b.radius = 0.25f + std::pow(rnd(), 2.0f) * 2.2f;
        b.pos = { (rnd() - 0.5f) * 70.0f, 0.0f, -12.0f - rnd() * 58.0f };
        b.ground = duneHeight(b.pos.x, b.pos.z);
        b.pos.y = b.ground + rnd() * (kSurfaceY - b.ground);
        b.speed = 0.5f + b.radius * 0.6f + rnd() * 0.4f;         // big bubbles rise faster
        b.wobble = 0.15f + rnd() * 0.35f;
        b.phase = rnd() * 6.28f;
        b.mi = gfx.instance(Mat::Bubble);
        b.mi->setParameter("opacity", 1.0f);
        b.mi->setParameter("bend", 6.0f);
        b.mi->setParameter("thickness", b.radius * 2.0f * kDepthScale);
        b.entity = gfx.createRenderable(gfx.sphere, b.mi, { .priority = 5 }, mSeaGroup);
        mBubbles.push_back(b);
    }

    // ---- dark: the road and the mountains along it
    mRoadGroup = gfx.createGroup(mRoot);
    // reaches nearly to the far plane, so its edge sits on the horizon and hides the sun's base
    mRoad = gfx.upload(makePlane(-600.0f, 600.0f, -680.0f, kRoadNear + 6.0f, 80, 120));
    mRoadMi = gfx.instance(Mat::Terrain);
    mRoadMi->setParameter("heightRange", float2{ -1.0f, 1.0f });
    mRoadMi->setParameter("gridCell", 4.0f);
    mRoadMi->setParameter("nearRange", float2{ -45.0f, 6.0f });
    mRoadMi->setParameter("sandTex", gfx.whiteTexture(), gfx.sampler(false));
    mRoadMi->setParameter("sandAmount", 0.0f);
    mRoadMi->setParameter("sandScale", 1.0f);
    mRoadMi->setParameter("sandFar", float3(0.0f));
    mRoadMi->setParameter("sandFade", float2{ 0.0f, 1.0f });
    gfx.createRenderable(mRoad, mRoadMi, {}, mRoadGroup);

    mMountainMi = gfx.instance(Mat::Wire);
    mMountainMi->setParameter("edgeWidth", 1.3f);
    // ranges are recycled to the far end (~285+ units out, x3.5): they fade in over the first
    // ~20 units of their approach (about two seconds of driving) and stay solid after that
    mMountainMi->setParameter("fadeRange", float2{ 268.0f * kDepthScale, 292.0f * kDepthScale });
    for (int k = 0; k < 4; ++k)
        mMountainMeshes.push_back(gfx.upload(makeMountains(70.0f, kRangeLength, 12, 9, 15.0f + 5.0f * float(k % 2),
                                                           k < 2 ? 1.0f : -1.0f, 7u + uint32_t(k) * 101u)));
    int ranges = int(std::ceil((kRoadNear - kRoadFar + kRangeLength) / kRangeSpacing));
    for (int i = 0; i < ranges; ++i)
        for (int s = 0; s < 2; ++s) {
            Mountain mt;
            float side = s == 0 ? 1.0f : -1.0f;
            mt.base = { side * kRoadHalfWidth, 0.0f, kRoadNear - float(i) * kRangeSpacing + (s ? kRangeSpacing * 0.5f : 0.0f) };
            mt.entity = gfx.createRenderable(mMountainMeshes[size_t((s ? 2 : 0) + (i % 2))], mMountainMi, {}, mRoadGroup);
            mMountains.push_back(mt);
        }

    setTheme(th);
}

void Background::setTheme(Theme const& th) {
    for (auto* mi : { mDunesMi, mRoadMi }) {
        mi->setParameter("lowColor", th.duneLow);
        mi->setParameter("highColor", th.duneHigh);
        mi->setParameter("gridColor", th.gridColor);
        mi->setParameter("gridNearColor", th.gridNearColor);
        mi->setParameter("gridGlow", th.gridGlow);
        mi->setParameter("gridAmount", th.gridAmount);
        mi->setParameter("sheen", th.groundSheen);
        mi->setParameter("nearColor", th.groundNear);
        mi->setParameter("caustics", th.caustics);
        mi->setParameter("causticColor", th.causticColor);
        mi->setParameter("time", 0.0f);
    }
    mDunesMi->setParameter("sandAmount", mSandTex ? th.sandAmount : 0.0f);
    mDunesMi->setParameter("sandFar", th.sandFar);
    mSurfaceMi->setParameter("windowColor", th.skyZenith * 1.6f);
    mSurfaceMi->setParameter("mirrorColor", th.skyMid);
    mSurfaceMi->setParameter("glintColor", th.hazeColor);
    {   // towards the sun, in the (pitched) view space the surface is drawn in
        float3 s = length(th.sunSpot) > 0.0f ? th.sunSpot : normalize(-th.sunDirection);
        float c = std::cos(-th.viewPitch), sn = std::sin(-th.viewPitch);
        mSurfaceMi->setParameter("toSun", normalize(float3{ s.x, s.y * c - s.z * sn, s.y * sn + s.z * c }));
    }
    mMountainMi->setParameter("fillColor", th.mountainFill);
    mMountainMi->setParameter("edgeColor", th.mountainEdge);
    mMountainMi->setParameter("edgeGlow", th.mountainGlow);
    for (auto& b : mBubbles) b.mi->setParameter("tint", th.bubbleTint);
    mRoadSpeed = th.roadSpeed;
    mPitch = th.viewPitch;

    // one landscape at a time
    mSea = th.underwater;
    mGfx->setVisible(mSeaGroup, mSea);
    mGfx->setVisible(mRoadGroup, !mSea);
    for (size_t i = 0; i < mBubbles.size(); ++i)
        if (int(i) >= th.bubbles) mGfx->setVisible(mBubbles[i].entity, false);
}

void Background::update(Gfx& gfx, float t, float dt, float2 pointer, Screen const& screen) {
    mParallax.x = approach(mParallax.x, pointer.x, 2.5f, dt);
    mParallax.y = approach(mParallax.y, pointer.y, 2.5f, dt);
    // Keep the landscape at a fixed distance from the camera whatever the output size.
    float3 rootPos{ -mParallax.x * 0.9f, -7.2f + mParallax.y * 0.35f, screen.distance - 16.8f - 4.0f };
    // Scaling about the camera leaves the picture unchanged but pushes every piece of the
    // landscape far behind the UI layer, so nothing can ever intersect the dock or windows.
    float3 cam = screen.cameraPos();
    mat4f push = mat4f::translation(cam) * mat4f::scaling(float3(kDepthScale)) * mat4f::translation(-cam);
    // looking up a little (underwater): the landscape tips down about the camera
    mat4f pitch = mat4f::translation(cam) * mat4f::rotation(-mPitch, float3{ 1, 0, 0 }) * mat4f::translation(-cam);
    gfx.setTransform(mRoot, pitch * push * mat4f::translation(rootPos) * mat4f::rotation(mParallax.x * 0.015f, float3{ 0, 1, 0 }));

    if (mSea) {
        mDunesMi->setParameter("time", t);
        mSurfaceMi->setParameter("time", t);
        for (auto& b : mBubbles) {
            b.pos.y += b.speed * dt;
            if (b.pos.y > kSurfaceY) b.pos.y = b.ground;            // popped: a new one leaves the sand
            float wob = std::sin(t * 1.3f + b.phase);
            float3 p = b.pos + float3{ wob * b.wobble, 0.0f, std::cos(t * 1.1f + b.phase) * b.wobble * 0.6f };
            // slightly flattened and breathing, like a real rising bubble
            float squash = 1.0f + 0.06f * std::sin(t * 3.0f + b.phase * 2.0f);
            // born tiny on the sand, it grows as it rises (like a real bubble as the pressure
            // drops), then pops at the surface
            float rise = clamp01((b.pos.y - b.ground) / std::max(kSurfaceY - b.ground, 1.0f));
            float grow = 0.12f + 0.88f * std::sqrt(rise);
            float pop = 1.0f - smoothstep(kSurfaceY - 1.2f, kSurfaceY, b.pos.y);
            float op = smoothstep(0.0f, 0.08f, rise) * pop;
            float r = b.radius * std::max(grow * pop, 0.001f);
            float3 sc{ r * squash, r * 0.88f / squash, r * squash };
            b.mi->setParameter("opacity", op);
            gfx.setTransform(b.entity, mat4f::translation(p) * mat4f::scaling(sc));
        }
    } else {
        // Driving: the grid and the mountains stream towards the viewer forever.
        mRoadOffset = std::fmod(mRoadOffset + mRoadSpeed * dt, 4.0f * 1000.0f);
        mRoadMi->setParameter("gridOffset", float2{ 0.0f, -mRoadOffset });
        float span = float(mMountains.size() / 2) * kRangeSpacing;
        for (auto& m : mMountains) {
            m.base.z += mRoadSpeed * dt;
            if (m.base.z - kRangeLength > kRoadNear) m.base.z -= span;   // passed us: back to the horizon
            gfx.setTransform(m.entity, mat4f::translation(m.base));
        }
    }
}

void Background::destroy(Gfx& gfx) {
    gfx.destroyEntity(mRoot);
    gfx.destroy(mDunes);
    gfx.destroy(mRoad);
    gfx.destroy(mSurface);
    if (mSandTex) gfx.engine().destroy(mSandTex);
    for (auto& m : mMountainMeshes) gfx.destroy(m);
}

} // namespace fd
