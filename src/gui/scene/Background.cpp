#include "scene/Background.h"

#include "util/Anim.h"

#include <math/half.h>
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
        // the long ridge sweeping from the bottom of the sun up to the right
        { { { 250, 700, 62 }, { 450, 705, 62 }, { 600, 740, 60 }, { 700, 752, 58 }, { 800, 753, 58 },
            { 900, 745, 60 }, { 1000, 722, 65 }, { 1100, 690, 72 }, { 1200, 648, 80 }, { 1300, 605, 90 },
            { 1390, 566, 100 }, { 1460, 580, 105 }, { 1550, 598, 110 }, { 2000, 600, 115 } }, 12.0f, 25.0f },
        // the dune in the bottom left corner
        { { { -300, 760, 45 }, { 0, 740, 45 }, { 100, 716, 45 }, { 200, 700, 47 }, { 350, 686, 50 },
            { 450, 695, 52 }, { 560, 730, 55 }, { 650, 770, 55 } }, 12.0f, 25.0f },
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

// Smooth value noise, about -1..1.
float valueNoise(float x, float y) {
    auto hash = [](int i, int j) {
        uint32_t h = uint32_t(i) * 374761393u + uint32_t(j) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return float((h ^ (h >> 16)) & 0xffff) / 32767.5f - 1.0f;
    };
    int i = int(std::floor(x)), j = int(std::floor(y));
    float fx = x - float(i), fy = y - float(j);
    float u = fx * fx * (3.0f - 2.0f * fx), v = fy * fy * (3.0f - 2.0f * fy);
    float a = hash(i, j), b = hash(i + 1, j), c = hash(i, j + 1), d = hash(i + 1, j + 1);
    return (a * (1.0f - u) + b * u) * (1.0f - v) + (c * (1.0f - u) + d * u) * v;
}

float sunsetHeight(std::vector<Ridge> const& ridges, float x, float z) {
    float h = kSunsetBase;
    for (auto const& r : ridges) h = smoothMax(h, r.heightAt(x, z, kSunsetBase), 1.5f);
    // ripples, the same size on screen near and far: in view angle across, log distance along
    float dist = std::max(kEyeBack - z, 1.0f);
    float u = x / dist, v = std::log(dist);
    float ripple = valueNoise(u * 9.0f + 3.1f, v * 7.0f) + 0.5f * valueNoise(u * 21.0f - 1.7f, v * 15.0f + 4.2f);
    return h + ripple * dist * 0.0045f;
}

// The sunset dunes, laid out evenly on screen: columns at fixed view angles, rows denser
// close to the viewer.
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
            m.uvs.push_back({ float(i) / nx, float(j) / nz });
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

void Background::update(Gfx& gfx, float t, float dt, float2 pointer, Screen const& screen) {
    mParallax.x = approach(mParallax.x, pointer.x, 2.5f, dt);
    mParallax.y = approach(mParallax.y, pointer.y, 2.5f, dt);
    // Keep the landscape at a fixed distance from the camera whatever the output size.
    float3 rootPos{ -mParallax.x * 0.9f, -kEyeHeight + mParallax.y * 0.35f, screen.distance - kEyeBack };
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
        gfx.setTransform(mSun, sky * mat4f::translation(float3{ mSunset.sun.x, mSunset.sun.y, 0.0f }) *
                                   mat4f::scaling(float3{ mSunset.sunRadius, mSunset.sunRadius, 1.0f }));
    }
}

void Background::destroy(Gfx& gfx) {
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
}

} // namespace fd
