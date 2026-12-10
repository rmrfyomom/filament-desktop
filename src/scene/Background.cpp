#include "scene/Background.h"

#include "util/Anim.h"

#include <math/mat4.h>

#include <cmath>

using namespace filament;
using filament::math::mat4f;

namespace fd {
namespace {

float duneHeight(float x, float z) {
    float h = 1.7f * std::sin(x * 0.085f + z * 0.045f) + 1.2f * std::sin(x * 0.19f - z * 0.11f + 1.3f) +
              0.5f * std::sin(x * 0.41f + z * 0.27f + 0.7f) + 0.25f * std::sin(x * 0.9f - z * 0.6f);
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

} // namespace

void Background::create(Gfx& gfx, Theme const& th) {
    mRoot = gfx.createGroup();

    mTerrain = gfx.upload(makeTerrain(180, 100, -90.0f, 90.0f, -140.0f, 12.0f));
    auto* tmi = mTerrainMi = gfx.instance(Mat::Terrain);
    tmi->setParameter("heightRange", float2{ -2.0f, 9.0f });
    tmi->setParameter("gridCell", 3.0f);
    tmi->setParameter("nearRange", float2{ -45.0f, 6.0f });
    gfx.createRenderable(mTerrain, tmi, { .castShadows = true, .receiveShadows = true }, mRoot);

    struct Spec { Shape::Kind kind; float3 pos; float size; int color; float metallic; float clearCoat; };
    // root-local positions: the ground sits around y = 0, the viewer is ~7 units above it.
    const Spec specs[] = {
        { Shape::Sphere, { -13.0f, 9.0f, -26.0f }, 2.2f, 0, 0.0f, 1.0f },
        { Shape::Torus,  { 10.5f, 10.5f, -22.0f }, 2.4f, 2, 0.0f, 1.0f },
        { Shape::Cube,   { 3.0f, 6.0f, -34.0f },   2.6f, 1, 0.0f, 1.0f },
        { Shape::Sphere, { 19.0f, 6.5f, -40.0f },  3.0f, 3, 0.0f, 1.0f },
        { Shape::Pill,   { -24.0f, 13.0f, -46.0f }, 3.2f, 4, 0.0f, 1.0f },
        { Shape::Sphere, { -4.0f, 14.5f, -30.0f }, 1.1f, 5, 0.6f, 1.0f },
        { Shape::Torus,  { -30.0f, 7.0f, -55.0f }, 3.6f, 3, 0.0f, 1.0f },
        { Shape::Cube,   { 26.0f, 14.0f, -60.0f }, 3.4f, 0, 0.0f, 1.0f },
        { Shape::Sphere, { 7.5f, 16.0f, -52.0f },  1.6f, 2, 0.0f, 1.0f },
        { Shape::Sphere, { -8.0f, 5.0f, -18.0f },  0.8f, 1, 0.0f, 1.0f },
        { Shape::Pill,   { 14.0f, 4.5f, -16.0f },  1.4f, 4, 0.0f, 1.0f },
        { Shape::Sphere, { 34.0f, 9.0f, -32.0f },  2.0f, 5, 0.9f, 0.5f },
        { Shape::Torus,  { -2.0f, 22.0f, -70.0f }, 5.0f, 1, 0.0f, 1.0f },
        { Shape::Sphere, { -40.0f, 18.0f, -70.0f }, 4.0f, 2, 0.0f, 1.0f },
    };
    float seed = 0.37f;
    for (auto const& s : specs) {
        auto rnd = [&]() { seed = std::fmod(seed * 9301.0f + 49297.0f, 233280.0f); return seed / 233280.0f; };
        auto* mi = gfx.instance(Mat::LitColor);
        mi->setParameter("metallic", s.metallic);
        mi->setParameter("clearCoat", s.clearCoat);
        mi->setParameter("emissive", float3(0.0f));
        Mesh const* mesh = &gfx.sphere;
        float3 scale(s.size);
        switch (s.kind) {
            case Shape::Sphere: mesh = &gfx.sphere; break;
            case Shape::Torus: mesh = &gfx.torus; break;
            case Shape::Cube: mesh = &gfx.cube.mesh(); scale = float3(s.size * 1.4f); break;
            case Shape::Pill: mesh = &gfx.pill.mesh(); scale = float3(s.size * 2.6f, s.size * 0.9f, s.size * 0.9f); break;
        }
        Shape shape;
        shape.entity = gfx.createRenderable(*mesh, mi, { .castShadows = true, .receiveShadows = true }, mRoot);
        shape.kind = s.kind;
        shape.mi = mi;
        shape.color = s.color;
        shape.base = s.pos;
        shape.scale = scale;
        shape.spinAxis = normalize(float3{ rnd() - 0.5f, 1.0f, rnd() - 0.5f });
        shape.spinSpeed = (0.08f + rnd() * 0.15f) * (rnd() > 0.5f ? 1.0f : -1.0f);
        shape.bobAmp = 0.35f + rnd() * 0.5f;
        shape.bobFreq = 0.25f + rnd() * 0.25f;
        shape.phase = rnd() * 6.28f;
        mShapes.push_back(shape);
    }
    setTheme(th);
}

void Background::setTheme(Theme const& th) {
    mTerrainMi->setParameter("lowColor", th.duneLow);
    mTerrainMi->setParameter("highColor", th.duneHigh);
    mTerrainMi->setParameter("gridColor", th.gridColor);
    mTerrainMi->setParameter("gridNearColor", th.gridNearColor);
    mTerrainMi->setParameter("gridGlow", th.gridGlow);
    mTerrainMi->setParameter("sheen", th.groundSheen);
    mTerrainMi->setParameter("nearColor", th.groundNear);
    for (auto& s : mShapes) {
        float4 c = th.shapeColors[s.color];
        s.mi->setParameter("baseColor", c.xyz);
        s.mi->setParameter("roughness", c.w);
    }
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
    gfx.setTransform(mRoot, push * mat4f::translation(rootPos) * mat4f::rotation(mParallax.x * 0.015f, float3{ 0, 1, 0 }));

    for (auto& s : mShapes) {
        float3 p = s.base + float3{ 0.0f, std::sin(t * s.bobFreq + s.phase) * s.bobAmp, 0.0f };
        mat4f r = mat4f::rotation(t * s.spinSpeed + s.phase, s.spinAxis);
        if (s.kind == Shape::Torus) r = r * mat4f::rotation(1.1f, float3{ 1, 0, 0 });
        gfx.setTransform(s.entity, mat4f::translation(p) * r * mat4f::scaling(s.scale));
    }
}

void Background::destroy(Gfx& gfx) {
    gfx.destroyEntity(mRoot);
    gfx.destroy(mTerrain);
}

} // namespace fd
