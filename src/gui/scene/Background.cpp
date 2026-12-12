#include "scene/Background.h"

#include "util/Anim.h"

#include <filament/Camera.h>
#include <filament/RenderTarget.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament/Viewport.h>
#include <math/half.h>
#include <utils/EntityManager.h>
#include <math/mat4.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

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
            m.uvs.push_back({ dx.y / (2.0f * e), dz.y / (2.0f * e) });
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

constexpr float kSurfaceY = 24.0f;   // water surface, root-local (camera ~7)

// ---- the sunset (dark theme)

// Where the camera is in the landscape (root-local, see update()), and the reference picture
// the scene is matched to (the dark theme's design, 1640x959: its centre and pixels per tangent).
constexpr float kEyeHeight = 7.2f, kEyeBack = 20.8f;
constexpr float kRefPx = 479.5f / 0.267949f, kRefCx = 820.0f, kRefCy = 479.5f;
// the sun, stars and anything else drawn in front of the sky: this far from the camera
// (world units; past every dune, short of the far plane)
constexpr float kSkyDistance = 640.0f * kDepthScale;

// The landscape point seen at pixel (px, py) of the reference picture, `dist` units away.
float3 landscapeAt(float px, float py, float dist, float pitch) {
    float3 v{ (px - kRefCx) / kRefPx * dist, (kRefCy - py) / kRefPx * dist, -dist };   // view space
    float c = std::cos(pitch), s = std::sin(pitch);   // untip the landscape (see update())
    return float3{ v.x, v.y * c - v.z * s, v.y * s + v.z * c } + float3{ 0.0f, kEyeHeight, kEyeBack };
}

// A dune ridge, traced over the reference picture: its crest at a few pixels, each with how far
// away it is; across it, the sand falls off over `front` units towards the viewer and `back`
// units away from them.
struct RidgeTrace {
    struct Point { float px, py, dist; };
    std::vector<Point> crest;
    float front, back, ends = 25.0f;
};

float sq(float v) { return v * v; }

// The same ridge in the landscape: the crest as height and depth along x.
struct Ridge {
    std::vector<float3> crest;   // (x, height, z), x ascending
    float front, back;
    float ends;                  // how far past its ends it takes to sink

    float heightAt(float x, float z, float base) const {
        size_t n = crest.size();
        float3 c;
        float taper = 1.0f;   // past its traced ends a ridge sinks into the sand
        if (x <= crest.front().x) {
            c = crest.front();
            taper = std::exp(-sq((x - c.x) / ends));
        } else if (x >= crest.back().x) {
            c = crest.back();
            taper = std::exp(-sq((x - c.x) / ends));
        } else {
            size_t i = 0;
            while (crest[i + 1].x < x) ++i;
            float t = (x - crest[i].x) / (crest[i + 1].x - crest[i].x);
            // Catmull-Rom through the neighbours: a smooth crest line
            float3 p0 = crest[i > 0 ? i - 1 : 0], p1 = crest[i], p2 = crest[i + 1], p3 = crest[std::min(i + 2, n - 1)];
            float t2 = t * t, t3 = t2 * t;
            c = 0.5f * ((2.0f * p1) + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                        (3.0f * p1 - p0 - 3.0f * p2 + p3) * t3);
        }
        float dz = z - c.z;
        float w = dz > 0.0f ? front : back;
        return base + (c.y - base) * taper * std::exp(-sq(dz / w));
    }
};

float smoothMax(float a, float b, float k) {
    float h = std::max(k - std::abs(a - b), 0.0f);
    return std::max(a, b) + h * h * 0.25f / k;
}

std::vector<Ridge> sunsetRidges(float pitch) {
    // far to near; pixels on the reference, distance in landscape units
    static const RidgeTrace kTraces[] = {
        // the far dunes the sun sets behind
        { { { -400, 590, 380 }, { 300, 590, 380 }, { 520, 576, 380 }, { 700, 577, 380 }, { 820, 579, 380 },
            { 950, 579, 380 }, { 1100, 584, 380 }, { 2000, 592, 380 } }, 40.0f, 60.0f, 200.0f },
        // the tall dune on the left
        { { { -400, 490, 150 }, { 0, 474, 150 }, { 60, 463, 150 }, { 110, 460, 150 }, { 200, 477, 150 },
            { 300, 497, 150 }, { 400, 530, 150 }, { 480, 556, 150 }, { 560, 578, 150 }, { 700, 610, 150 } }, 35.0f, 60.0f, 60.0f },
        // the dunes on the right
        { { { 850, 610, 240 }, { 1000, 580, 240 }, { 1100, 553, 240 }, { 1200, 539, 240 }, { 1300, 522, 240 },
            { 1400, 510, 240 }, { 1500, 497, 240 }, { 1560, 496, 240 }, { 1640, 504, 240 }, { 2000, 515, 240 } }, 40.0f, 60.0f, 80.0f },
    };
    std::vector<Ridge> ridges;
    for (auto const& tr : kTraces) {
        Ridge r{ {}, tr.front, tr.back, tr.ends };
        for (auto const& p : tr.crest) r.crest.push_back(landscapeAt(p.px, p.py, p.dist, pitch));
        std::sort(r.crest.begin(), r.crest.end(), [](float3 a, float3 b) { return a.x < b.x; });
        ridges.push_back(std::move(r));
    }
    return ridges;
}

constexpr float kSunsetBase = -3.0f;   // the valleys between the dunes
// The near sand rolls towards the viewer (dunes.mat), by distance: it rises out of the sand
// between the last two distances (in front of the ridges above, which stay where they are) and
// sinks back between the first two, before it can grow over the viewer.
constexpr float4 kRolling{ 25.0f, 60.0f, 110.0f, 160.0f };
// It is one tile of dunes, kRollTile.y long, scrolled past over and over (its far end joins
// its near end), kRollTile.x wide about the middle; its contour lines repeat every kLineRepeat.
constexpr float2 kRollTile{ 280.0f, 1280.0f };
constexpr double kLineRepeat = 14.0;
// Smooth value noise, about -1..1; repeating every `period` along y, if given.
float valueNoise(float x, float y, int period = 0) {
    auto hash = [](int i, int j) {
        uint32_t h = uint32_t(i) * 374761393u + uint32_t(j) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return float((h ^ (h >> 16)) & 0xffff) / 32767.5f - 1.0f;
    };
    int i = int(std::floor(x)), j = int(std::floor(y));
    float fx = x - float(i), fy = y - float(j);
    float u = fx * fx * (3.0f - 2.0f * fx), v = fy * fy * (3.0f - 2.0f * fy);
    int j1 = j + 1;
    if (period > 0) j = ((j % period) + period) % period, j1 = ((j1 % period) + period) % period;
    float a = hash(i, j), b = hash(i + 1, j), c = hash(i, j1), d = hash(i + 1, j1);
    return (a * (1.0f - u) + b * u) * (1.0f - v) + (c * (1.0f - u) + d * u) * v;
}

float sunsetHeight(std::vector<Ridge> const& ridges, float x, float z) {
    float h = kSunsetBase;
    for (auto const& r : ridges) h = smoothMax(h, r.heightAt(x, z, kSunsetBase), 1.5f);
    // ripples, the same size on screen near and far: in view angle across, log distance along
    float dist = std::max(kEyeBack - z, 1.0f);
    float u = x / dist, v = std::log(dist);
    float ripple = valueNoise(u * 9.0f + 3.1f, v * 7.0f) + 0.5f * valueNoise(u * 21.0f - 1.7f, v * 15.0f + 4.2f);
    // (near by, the rolling sand brings its own)
    return h + ripple * dist * 0.0045f * smoothstep(kRolling.z, kRolling.w, dist);
}

// The sunset dunes that stay put, laid out evenly on screen: columns at fixed view angles, rows
// denser close to the viewer. uv holds the slope (height per unit x, per unit z): the rolling
// sand is added on top of it (dunes.mat).
MeshData makeSunsetDunes(float pitch) {
    auto ridges = sunsetRidges(pitch);
    constexpr int nx = 300, nz = 200;
    constexpr float zNear = 14.0f, zFar = -430.0f, halfAngle = 0.8f;
    MeshData m;
    auto pos = [&](float x, float z) { return float3{ x, sunsetHeight(ridges, x, z), z }; };
    for (int j = 0; j <= nz; ++j) {
        float z = zNear - (zNear - zFar) * std::pow(float(j) / nz, 1.5f);
        float dist = kEyeBack - z;
        for (int i = 0; i <= nx; ++i) {
            float x = (2.0f * float(i) / nx - 1.0f) * halfAngle * dist;
            float3 p = pos(x, z);
            const float e = 0.1f;
            float3 dx = pos(x + e, z) - pos(x - e, z);
            float3 dz = pos(x, z + e) - pos(x, z - e);
            m.positions.push_back(p);
            m.normals.push_back(normalize(cross(dz, dx)));
            m.uvs.push_back({ dx.y / (2.0f * e), dz.y / (2.0f * e) });
        }
    }
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            uint16_t a = uint16_t(j * (nx + 1) + i), b = uint16_t(a + 1), c = uint16_t(a + nx + 1), d = uint16_t(c + 1);
            m.indices.insert(m.indices.end(), { a, b, c, b, d, c });   // rows run away from the viewer
        }
    return m;
}

// A quad facing the camera at view tangent `centre`, `half` tangent units across, at depth -1:
// drawn kSkyDistance away (scaled by it). uv runs -1..1, plus `uvBase`.
void addSkyQuad(MeshData& m, float2 centre, float half, float2 uvBase) {
    auto base = uint16_t(m.positions.size());
    for (int k = 0; k < 4; ++k) {
        float2 corner{ k & 1 ? 1.0f : -1.0f, k & 2 ? 1.0f : -1.0f };
        m.positions.push_back({ centre.x + corner.x * half, centre.y + corner.y * half, -1.0f });
        m.normals.push_back({ 0.0f, 0.0f, 1.0f });
        m.uvs.push_back(corner + uvBase);
    }
    m.indices.insert(m.indices.end(), { base, uint16_t(base + 1), uint16_t(base + 2), uint16_t(base + 2),
                                        uint16_t(base + 1), uint16_t(base + 3) });
}

// The rolling sand's tile: long ridges across the view, wavy, broken, of varying height, each
// steeper on the side facing the viewer; and ripples. Every one of its patterns repeats along
// z within the tile, so its ends join.
float rollingSand(float x, float z) {
    constexpr float kGap = 40.0f;                          // one ridge every so often ...
    const float kRidges = kRollTile.y / kGap;              // ... this many in the tile
    auto hash = [](float n) {                              // 0..1
        n = n * 0.1031f - std::floor(n * 0.1031f);
        n *= n + 33.33f;
        n *= n + n;
        return n - std::floor(n);
    };
    auto wrap = [](float v, float period) { return v - period * std::floor(v / period); };
    float cell = std::floor(z / kGap), sum = 0.0f;
    // a crest wanders up to a gap from its place, its back reaches ~1.8 gaps further
    for (int j = -3; j <= 4; ++j) {
        float i = cell + float(j), id = wrap(i, kRidges) * 7.0f;
        float r0 = hash(id), r1 = hash(id + 1.0f), r2 = hash(id + 2.0f), r3 = hash(id + 3.0f), r4 = hash(id + 4.0f);
        if (r0 < 0.12f) continue;   // now and then a gap
        float crest = i * kGap + (r1 - 0.5f) * 0.5f * kGap + 25.0f * std::sin(x / 40.0f + r2 * 6.2832f) +
                      6.0f * std::sin(x / 19.0f + r3 * 6.2832f);
        float along = 0.35f + 0.65f * smoothstep(-0.8f, 1.0f, std::sin(x / (40.0f + 40.0f * r1) + r0 * 20.0f));
        // (never as high as the eye, 10.2 above the valleys)
        float height = (3.5f + 4.5f * r4) * along;
        float dz = z - crest;
        float w = (dz > 0.0f ? 10.0f : 22.0f) * (0.8f + 0.4f * r2);
        float g = height * std::exp(-dz * dz / (w * w));
        sum += g * g * g * g;   // where ridges meet, about the taller one
    }
    float h = std::pow(sum, 0.25f);
    // ripples, repeating along z with the tile
    h += 0.25f * valueNoise(x / 6.0f + 3.1f, z / 8.0f, int(kRollTile.y / 8.0f));
    h += 0.12f * valueNoise(x / 2.5f - 1.7f, z / 4.0f, int(kRollTile.y / 4.0f));
    return h;
}

// The tile baked into a texture of heights (r16f; wraps along z, dunes.mat samples it)
filament::Texture* makeRollingSand(filament::Engine& engine) {
    using filament::Texture;
    using filament::math::half;
    constexpr uint32_t w = 512, h = 2048;
    auto* data = static_cast<half*>(std::malloc(size_t(w) * h * sizeof(half)));
    for (uint32_t j = 0; j < h; ++j) {
        float z = (float(j) + 0.5f) / h * kRollTile.y;
        for (uint32_t i = 0; i < w; ++i) {
            float x = ((float(i) + 0.5f) / w - 0.5f) * kRollTile.x;
            data[size_t(j) * w + i] = half(rollingSand(x, z));
        }
    }
    Texture* tex = Texture::Builder()
                       .width(w)
                       .height(h)
                       .levels(1)
                       .format(Texture::InternalFormat::R16F)
                       .sampler(Texture::Sampler::SAMPLER_2D)
                       .build(engine);
    tex->setImage(engine, 0,
                  Texture::PixelBufferDescriptor(data, size_t(w) * h * sizeof(half), Texture::Format::R,
                                                 Texture::Type::HALF, [](void* p, size_t, void*) { std::free(p); }));
    return tex;
}

// The glow around the sun: the reference picture's sky without its stars (and filled in under
// the sun and the dunes), assets/textures/sunset_sky.png, converted to scene colours. The image
// stores the square root of each sRGB value: finer steps in the near-black, where 8 bits of
// plain sRGB would show as contour lines.
filament::Texture* makeGlowTexture(filament::Engine& engine, Bitmap const& image) {
    using filament::Texture;
    using filament::math::half4;
    size_t n = size_t(image.width) * size_t(image.height);
    auto* data = static_cast<half4*>(std::malloc(n * sizeof(half4)));
    auto decode = [](uint8_t v) { float s = v / 255.0f; return srgbToLinear(s * s); };
    for (size_t i = 0; i < n; ++i) {
        uint8_t const* p = &image.pixels[i * 4];
        float3 c = sceneColorFor({ decode(p[0]), decode(p[1]), decode(p[2]) });
        data[i] = half4(c.x, c.y, c.z, 1.0f);
    }
    Texture* tex = Texture::Builder()
                       .width(uint32_t(image.width))
                       .height(uint32_t(image.height))
                       .levels(1)
                       .format(Texture::InternalFormat::RGBA16F)
                       .sampler(Texture::Sampler::SAMPLER_2D)
                       .build(engine);
    tex->setImage(engine, 0,
                  Texture::PixelBufferDescriptor(data, n * sizeof(half4), Texture::Format::RGBA, Texture::Type::HALF,
                                                 [](void* b, size_t, void*) { std::free(b); }));
    return tex;
}

// The stars of the reference picture: pixel position, size (dots: radius, about 1.7 standard
// deviations; sparkles: arm length), brightness, and whether it's a sparkle. Laid out by their
// place across the screen, whatever its shape.
struct Star { float px, py, size, bright; bool sparkle; };
constexpr Star kStars[] = {
    {  677,  31, 1.45f, 0.73f, false }, {  481,  40, 1.33f, 0.64f, false }, {  890,  55, 1.39f, 0.88f, false },
    { 1485,  57, 1.33f, 0.53f, false }, {  493, 102, 1.45f, 0.72f, false }, { 1296, 113, 1.86f, 0.99f, false },
    { 1153, 120, 1.39f, 0.84f, false }, {  340, 133, 1.33f, 0.21f, false }, {  647, 133, 1.33f, 0.75f, false },
    {  362, 143, 1.45f, 0.82f, false }, { 1476, 145, 1.33f, 0.48f, false }, {  627, 156, 1.57f, 0.97f, false },
    {  303, 161, 1.33f, 0.28f, false }, {  865, 162, 1.45f, 0.26f, false }, {  851, 163, 1.39f, 0.80f, false },
    {  749, 169, 1.33f, 0.79f, false }, { 1578, 179, 1.62f, 0.97f, false }, {  194, 182, 2.09f, 0.99f, false },
    { 1394, 183, 1.16f, 0.22f, false }, { 1018, 184, 1.28f, 0.36f, false }, { 1226, 185, 1.45f, 0.77f, false },
    {  467, 192, 1.33f, 0.52f, false }, { 1310, 193, 1.57f, 0.99f, false }, {  571, 195, 1.39f, 0.91f, false },
    {  288, 198, 1.39f, 0.88f, false }, {  847, 201, 1.39f, 0.95f, false }, { 1349, 203, 1.33f, 0.20f, false },
    { 1117, 207, 1.33f, 0.57f, false }, { 1398, 210, 1.39f, 0.55f, false }, { 1374, 212, 1.86f, 1.00f, false },
    {  633, 218, 1.45f, 0.96f, false }, { 1443, 224, 1.62f, 1.00f, false }, {  811, 230, 1.57f, 0.20f, false },
    {  286, 233, 1.74f, 1.00f, false }, { 1207, 236, 1.33f, 0.61f, false }, {  117, 241, 1.33f, 0.20f, false },
    {  717, 243, 1.39f, 0.86f, false }, { 1206, 245, 1.39f, 0.46f, false }, {  334, 248, 1.51f, 0.98f, false },
    {  204, 255, 1.33f, 0.85f, false }, {   45, 261, 1.39f, 0.83f, false }, {  140, 262, 1.92f, 1.00f, false },
    {  804, 265, 1.33f, 0.73f, false }, {  258, 267, 2.03f, 1.00f, false }, {  762, 268, 1.45f, 0.60f, false },
    {  232, 272, 1.33f, 0.18f, false }, { 1018, 276, 1.45f, 0.72f, false }, { 1230, 278, 1.39f, 0.75f, false },
    {  899, 279, 1.33f, 0.17f, false }, {  363, 281, 1.45f, 0.86f, false }, {  527, 283, 1.45f, 0.78f, false },
    {  667, 283, 1.39f, 0.76f, false }, { 1109, 283, 1.45f, 0.54f, false }, {  990, 294, 1.74f, 0.98f, false },
    { 1500, 306, 1.45f, 0.93f, false }, { 1591, 307, 1.86f, 1.00f, false }, {  252, 308, 1.45f, 0.88f, false },
    {  354, 311, 1.51f, 0.29f, false }, { 1028, 327, 1.28f, 0.55f, false }, {  717, 337, 1.39f, 0.55f, false },
    {  199, 344, 1.45f, 0.79f, false }, {  805, 348, 1.33f, 0.54f, false }, { 1331, 357, 1.39f, 0.15f, false },
    {   53, 364, 1.45f, 0.31f, false }, { 1308, 370, 1.39f, 0.73f, false }, {   97, 380, 1.33f, 0.82f, false },
    { 1361, 380, 1.45f, 0.36f, false }, { 1108, 382, 1.33f, 0.52f, false }, {  750, 386, 1.33f, 0.33f, false },
    {   81, 396, 2.15f, 0.97f, false }, {  264, 398, 2.03f, 0.92f, false }, {  619, 400, 1.33f, 0.20f, false },
    {  947, 404, 1.39f, 0.17f, false }, {  477, 405, 1.57f, 0.85f, false }, {  962, 418, 1.45f, 0.60f, false },
    {  640, 424, 1.33f, 0.55f, false }, {  376, 448, 1.33f, 0.14f, false }, {  974, 453, 1.28f, 0.44f, false },
    {  429, 460, 1.39f, 0.65f, false }, {  365, 475, 1.33f, 0.42f, false }, { 1100, 477, 2.09f, 0.13f, false },
    { 1357, 307, 11.5f, 1.0f, true }, {  238, 323, 11.5f, 1.0f, true }, { 1497, 400, 9.0f, 1.0f, true },
    { 1179, 434, 7.0f, 1.0f, true }, {  538, 460, 7.0f, 1.0f, true },
};

MeshData makeStars(float aspect) {
    MeshData m;
    for (Star const& s : kStars) {
        float2 at{ (s.px / 1640.0f - 0.5f) * aspect * (2.0f * kRefCy / kRefPx), (kRefCy - s.py) / kRefPx };
        float half = (s.sparkle ? s.size : s.size * 2.1f) / kRefPx;
        float level = std::round(std::clamp(s.bright, 0.0f, 1.0f) * 15.0f);
        addSkyQuad(m, at, half, { 4.0f * level, s.sparkle ? 4.0f : 0.0f });
    }
    return m;
}

} // namespace

void Background::create(Gfx& gfx, Theme const& th, Bitmap const& sand, Bitmap const& sunsetSky) {
    mGfx = &gfx;
    mRoot = gfx.createGroup();

    // ---- light: the sea floor and its bubbles
    mSeaGroup = gfx.createGroup(mRoot);
    mDunes = gfx.upload(makeTerrain(180, 100, -90.0f, 90.0f, -140.0f, 12.0f));
    mDunesMi = gfx.instance(Mat::Terrain);
    mDunesMi->setParameter("heightRange", float2{ -2.0f, 9.0f });
    mDunesMi->setParameter("nearRange", float2{ -45.0f, 6.0f });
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
    Entity floor = gfx.createRenderable(mDunes, mDunesMi, { .castShadows = false, .receiveShadows = false }, mSeaGroup);

    // the water surface overhead
    mSurface = gfx.upload(makePlane(-300.0f, 300.0f, -320.0f, 60.0f, 40, 40));
    mSurfaceMi = gfx.instance(Mat::WaterSurface);
    mSurfaceMi->setParameter("fadeRange", float2{ 25.0f * kDepthScale, 170.0f * kDepthScale });
    Entity surf = gfx.createRenderable(mSurface, mSurfaceMi, { .priority = 1, .culling = false }, mSeaGroup);   // under all UI
    gfx.setTransform(surf, mat4f::translation(float3{ 0.0f, kSurfaceY, 0.0f }));

    // the bubbles' surroundings, rendered into a cube map they reflect: the floor and the
    // surface (and the sky, set when captured), seen from the middle of where they rise
    {
        using namespace filament;
        Engine& engine = gfx.engine();
        constexpr uint32_t kSize = 256;
        mCaptureScene = engine.createScene();
        mCaptureScene->addEntity(floor);
        mCaptureScene->addEntity(surf);
        mEnvCube = Texture::Builder()
                       .width(kSize)
                       .height(kSize)
                       .levels(1)
                       .sampler(Texture::Sampler::SAMPLER_CUBEMAP)
                       .format(Texture::InternalFormat::RGBA16F)
                       .usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE)
                       .build(engine);
        mCaptureDepth = Texture::Builder()
                            .width(kSize)
                            .height(kSize)
                            .levels(1)
                            .format(Texture::InternalFormat::DEPTH24)
                            .usage(Texture::Usage::DEPTH_ATTACHMENT)
                            .build(engine);
        for (int i = 0; i < 6; ++i) {
            mCaptureTarget[i] = RenderTarget::Builder()
                                    .texture(RenderTarget::AttachmentPoint::COLOR, mEnvCube)
                                    .face(RenderTarget::AttachmentPoint::COLOR, Texture::CubemapFace(i))
                                    .texture(RenderTarget::AttachmentPoint::DEPTH, mCaptureDepth)
                                    .build(engine);
            mCaptureCameraEntity[i] = utils::EntityManager::get().create();
            mCaptureCamera[i] = engine.createCamera(mCaptureCameraEntity[i]);
            mCaptureCamera[i]->setProjection(90.0, 1.0, 0.1, 700.0 * kDepthScale, Camera::Fov::VERTICAL);
            mCaptureCamera[i]->setExposure(kExposure);
            View* v = engine.createView();
            v->setScene(mCaptureScene);
            v->setCamera(mCaptureCamera[i]);
            v->setRenderTarget(mCaptureTarget[i]);
            v->setViewport({ 0, 0, kSize, kSize });
            v->setPostProcessingEnabled(false);   // linear, before tone mapping: what the scene emits
            v->setShadowingEnabled(false);
            v->setAmbientOcclusionOptions({ .enabled = false });
            mCaptureView[i] = v;
        }
    }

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
        b.mi->setParameter("envMap", mEnvCube, TextureSampler(TextureSampler::MagFilter::LINEAR));
        b.entity = gfx.createRenderable(gfx.sphere, b.mi, { .priority = 5 }, mSeaGroup);
        mBubbles.push_back(b);
    }

    // ---- dark: the sunset (the dunes are built with the theme, they depend on its view)
    mSunsetGroup = gfx.createGroup(mRoot);
    mSunsetMi = gfx.instance(Mat::Dunes);
    // the glow is behind the sun and the stars, which blend over it
    mSkyQuad = gfx.upload([] { MeshData m; addSkyQuad(m, float2(0.0f), 1.0f, float2(0.0f)); return m; }());
    mGlowMi = gfx.instance(Mat::SkySprite);
    mGlowMi->setParameter("kind", 2.0f);
    mGlow = gfx.createRenderable(mSkyQuad, mGlowMi, { .priority = 0, .culling = false });
    mSunMi = gfx.instance(Mat::SkySprite);
    mSunMi->setParameter("kind", 1.0f);
    mSun = gfx.createRenderable(mSkyQuad, mSunMi, { .priority = 1, .culling = false });
    mStarMi = gfx.instance(Mat::SkySprite);
    mStarMi->setParameter("kind", 0.0f);
    mGlowTex = sunsetSky.empty() ? nullptr : makeGlowTexture(gfx.engine(), sunsetSky);
    filament::TextureSampler clamp(filament::TextureSampler::MagFilter::LINEAR);
    for (auto* mi : { mGlowMi, mSunMi, mStarMi }) mi->setParameter("glowImage", mGlowTex ? mGlowTex : gfx.whiteTexture(), clamp);
    // the image is the reference picture's sky: from view tangents to its pixels, then its uv
    mGlowMi->setParameter("glowMap", float4{ kRefPx / 1640.0f, -kRefPx / 959.0f, kRefCx / 1640.0f, kRefCy / 959.0f });

    setTheme(th);
}

void Background::setTheme(Theme const& th) {
    mCaptureDirty = true;   // new colours to reflect
    mDunesMi->setParameter("lowColor", th.duneLow);
    mDunesMi->setParameter("highColor", th.duneHigh);
    mDunesMi->setParameter("nearColor", th.groundNear);
    mDunesMi->setParameter("caustics", th.caustics);
    mDunesMi->setParameter("causticColor", th.causticColor);
    mDunesMi->setParameter("time", 0.0f);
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
    for (auto& b : mBubbles) b.mi->setParameter("tint", th.bubbleTint);
    mPitch = th.viewPitch;

    Theme::Sunset const& ss = th.sunset;
    mSunset = ss;
    if (ss.enabled) {
        if (!mSunsetDunes.vb) {
            mSunsetDunes = mGfx->upload(makeSunsetDunes(th.viewPitch));
            mGfx->createRenderable(mSunsetDunes, mSunsetMi, { .culling = false }, mSunsetGroup);
        }
        auto* mi = mSunsetMi;
        mi->setParameter("gold", sceneColorFor(ss.lineColors[0]));
        mi->setParameter("coral", sceneColorFor(ss.lineColors[1]));
        mi->setParameter("pink", sceneColorFor(ss.lineColors[2]));
        mi->setParameter("magenta", sceneColorFor(ss.lineColors[3]));
        mi->setParameter("stops", ss.lineStops);
        mi->setParameter("spacing", ss.lineSpacing);
        mi->setParameter("eyeZ", kEyeBack);
        if (!mRollTex) mRollTex = makeRollingSand(mGfx->engine());
        filament::TextureSampler tile(filament::TextureSampler::MinFilter::LINEAR, filament::TextureSampler::MagFilter::LINEAR);
        tile.setWrapModeS(filament::TextureSampler::WrapMode::CLAMP_TO_EDGE);
        tile.setWrapModeT(filament::TextureSampler::WrapMode::REPEAT);
        mi->setParameter("rollMap", mRollTex, tile);
        mi->setParameter("rolling", kRolling);
        mi->setParameter("rollTile", kRollTile);
        mi->setParameter("light", ss.lineLight);
        // the sun as a point light far behind the dunes (world units, from the camera)
        mi->setParameter("sunPos", normalize(float3{ ss.sun.x, ss.sun.y, -1.0f }) * (600.0f * kDepthScale));
        // (in the reference: black from y 760 down, dim from 700)
        mi->setParameter("fade", float4{ 30.0f * kDepthScale, 60.0f * kDepthScale, -0.165f, -0.115f });
        // (in the reference: x 550..1050, y 575..610)
        mi->setParameter("haze", float4{ ss.sun.x, ss.sun.y - 0.012f, 0.15f, 0.010f });
        mi->setParameter("glare", float2{ 0.3f, 0.2f });
        mSunMi->setParameter("sunTop", sceneColorFor(ss.sunTop));
        mSunMi->setParameter("sunBottom", sceneColorFor(ss.sunBottom));
        mSunMi->setParameter("stripeColor", sceneColorFor(ss.sunStripe));
        mSunMi->setParameter("stripes", float3{ ss.stripeTop, ss.stripePeriod, 0.0f });
        mSunMi->setParameter("stripeWidth", ss.stripeWidth);
        mStarMi->setParameter("star", sceneColorFor(ss.star));
        mStarMi->setParameter("sparkle", sceneColorFor(ss.sparkle));
    }

    // one landscape at a time
    mSea = th.underwater;
    mGfx->setVisible(mSeaGroup, mSea);
    mGfx->setVisible(mSunsetGroup, ss.enabled);
    mGfx->setVisible(mGlow, ss.enabled && mGlowTex);
    mGfx->setVisible(mSun, ss.enabled);
    if (mStars) mGfx->setVisible(mStars, ss.enabled);
    for (size_t i = 0; i < mBubbles.size(); ++i)
        if (int(i) >= th.bubbles) mGfx->setVisible(mBubbles[i].entity, false);
}

void Background::update(Gfx& gfx, float t, float dt, float2 pointer, Screen const& screen, float desktop) {
    mParallax.x = approach(mParallax.x, pointer.x, 2.5f, dt);
    mParallax.y = approach(mParallax.y, pointer.y, 2.5f, dt);
    // Keep the landscape at a fixed distance from the camera whatever the output size.
    // (each desktop over moves the camera this far to the side: landscape units)
    constexpr float kDesktopShift = 3.5f;
    float3 rootPos{ -mParallax.x * 0.9f - desktop * kDesktopShift, -kEyeHeight + mParallax.y * 0.35f,
                    screen.distance - kEyeBack };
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
    } else if (mSunset.enabled) {
        // The sun and the stars hang in front of the sky, fixed on screen (no parallax).
        float aspect = screen.wPt / std::max(screen.hPt, 1.0f);
        if (std::abs(aspect - mStarAspect) > 1e-3f) {
            mStarAspect = aspect;
            if (mStars) gfx.destroyEntity(mStars);
            gfx.destroy(mStarMesh);
            mStarMesh = gfx.upload(makeStars(aspect));
            mStars = gfx.createRenderable(mStarMesh, mStarMi, { .culling = false });
        }
        mat4f sky = mat4f::translation(cam) * mat4f::scaling(float3(kSkyDistance));
        gfx.setTransform(mStars, sky);
        gfx.setTransform(mGlow, sky);
        // the sand rolls towards the viewer
        mTravel += double(mSunset.duneSpeed) * dt;
        mSunsetMi->setParameter("scroll", float2{ float(std::fmod(mTravel, double(kRollTile.y))),
                                                  float(std::fmod(mTravel, kLineRepeat)) });
        gfx.setTransform(mSun, sky * mat4f::translation(float3{ mSunset.sun.x, mSunset.sun.y, 0.0f }) *
                                   mat4f::scaling(float3{ mSunset.sunRadius, mSunset.sunRadius, 1.0f }));
    }
}

void Background::captureEnvironment(filament::Renderer& renderer, filament::Skybox* sky, filament::IndirectLight* ibl,
                                    Entity sun, filament::View::FogOptions const& fog) {
    using namespace filament;
    mCaptureScene->setSkybox(sky);
    mCaptureScene->setIndirectLight(ibl);
    if (mCaptureSun != sun) {
        if (mCaptureSun) mCaptureScene->remove(mCaptureSun);
        mCaptureScene->addEntity(sun);
        mCaptureSun = sun;
    }
    // from the middle of where the bubbles rise (root-local), in world space
    mat4f root = mGfx->tm().getWorldTransform(mGfx->tm().getInstance(mRoot));
    float4 c = root * float4{ 0.0f, (kSurfaceY + 2.0f) * 0.5f, -40.0f, 1.0f };
    float3 eye = c.xyz / c.w;
    // the cube's faces in the usual order (+x, -x, +y, -y, +z, -z), each seen the usual way up
    static const float3 kDir[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static const float3 kUp[6] = { { 0, -1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, { 0, -1, 0 } };
    for (int i = 0; i < 6; ++i) {
        mCaptureCamera[i]->lookAt(eye, eye + kDir[i], kUp[i]);
        mCaptureView[i]->setFogOptions(fog);
        renderer.render(mCaptureView[i]);
    }
    mCaptureDirty = false;
}

void Background::releaseEnvironment() {
    if (!mCaptureScene) return;
    mCaptureScene->setSkybox(nullptr);
    mCaptureScene->setIndirectLight(nullptr);
    if (mCaptureSun) mCaptureScene->remove(mCaptureSun);
    mCaptureSun = {};
    mCaptureDirty = true;
}

void Background::destroy(Gfx& gfx) {
    {
        auto& engine = gfx.engine();
        for (int i = 0; i < 6; ++i) {
            engine.destroy(mCaptureView[i]);
            engine.destroy(mCaptureTarget[i]);
            engine.destroyCameraComponent(mCaptureCameraEntity[i]);
            utils::EntityManager::get().destroy(mCaptureCameraEntity[i]);
        }
        if (mCaptureScene) {
            mCaptureScene->setSkybox(nullptr);
            mCaptureScene->setIndirectLight(nullptr);
            engine.destroy(mCaptureScene);
        }
    }
    gfx.destroyEntity(mRoot);
    for (Entity e : { mGlow, mSun, mStars })
        if (e) gfx.destroyEntity(e);
    gfx.destroy(mDunes);
    gfx.destroy(mSurface);
    gfx.destroy(mSunsetDunes);
    gfx.destroy(mSkyQuad);
    gfx.destroy(mStarMesh);
    if (mSandTex) gfx.engine().destroy(mSandTex);
    if (mGlowTex) gfx.engine().destroy(mGlowTex);
    if (mEnvCube) gfx.engine().destroy(mEnvCube);
    if (mCaptureDepth) gfx.engine().destroy(mCaptureDepth);
    if (mRollTex) gfx.engine().destroy(mRollTex);
}

} // namespace fd
