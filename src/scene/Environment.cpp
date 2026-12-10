#include "scene/Environment.h"

#include "scene/Background.h"
#include "util/Anim.h"

#include <filament-iblprefilter/IBLPrefilterContext.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/Skybox.h>
#include <math/half.h>
#include <utils/EntityManager.h>

#include <cmath>
#include <cstdlib>
#include <cstring>

using namespace filament;
using filament::math::half4;

namespace fd {
namespace {

struct Softbox {
    float3 center;   // direction towards the panel
    float halfW, halfH;
    float intensity;
};

float softboxMask(float3 dir, Softbox const& b) {
    float c = dot(dir, b.center);
    if (c <= 0.0f) return 0.0f;
    float3 up = std::abs(b.center.y) > 0.95f ? float3{ 0, 0, 1 } : float3{ 0, 1, 0 };
    float3 right = normalize(cross(up, b.center));
    float3 upv = cross(b.center, right);
    float3 p = dir / c;
    float x = std::abs(dot(p, right)), y = std::abs(dot(p, upv));
    return (1.0f - smoothstep(b.halfW * 0.7f, b.halfW, x)) * (1.0f - smoothstep(b.halfH * 0.7f, b.halfH, y));
}

float3 skyRadiance(float3 d, Theme const& th, bool studio) {
    float3 col;
    if (d.y >= 0.0f) {
        float t = std::pow(d.y, 0.6f);
        float a = smoothstep(0.04f, 0.4f, t), b = smoothstep(0.3f, 0.9f, t);
        col = th.skyHorizon * (1.0f - a) + th.skyMid * a;
        col = col * (1.0f - b) + th.skyZenith * b;
    } else {
        float t = smoothstep(0.0f, 0.3f, -d.y);
        col = th.skyHorizon * (1.0f - t) + th.groundBounce * t * 0.85f;
    }
    // warm haze on the horizon in front of the viewer
    float3 glowDir = normalize(float3{ -0.25f, 0.05f, -1.0f });
    float g = std::max(dot(d, glowDir), 0.0f);
    col += th.hazeColor * th.hazeStrength * (std::pow(g, 10.0f) * 0.35f + std::pow(g, 60.0f) * 0.4f);

    if (th.retroSun) {
        // Retrowave sunset: a big disc sitting on the horizon, yellow at the top fading to
        // hot pink, with horizontal cuts across its lower half that get wider towards the
        // bottom. The dunes hide its base.
        float3 sd = normalize(float3{ 0.0f, 0.09f, -1.0f });
        float3 right = normalize(cross(float3{ 0, 1, 0 }, sd));
        float3 upv = cross(sd, right);
        float c = dot(d, sd);
        if (c > 0.0f) {
            const float R = 0.17f;
            float px = dot(d, right) / c / R, py = dot(d, upv) / c / R;
            float r = std::sqrt(px * px + py * py);
            // edges softened over ~2 texels of the sky texture so they stay smooth when magnified
            const float aa = 0.05f;
            float inside = 1.0f - smoothstep(1.0f - aa, 1.0f, r);
            if (py < 0.2f) {
                float f = (0.2f - py) * 6.0f;
                float gap = 0.1f + 0.45f * (0.2f - py) / 1.2f;
                float fr = f - std::floor(f);
                inside *= smoothstep(gap - aa * 3.0f, gap + aa * 3.0f, fr) * (1.0f - smoothstep(1.0f - aa * 3.0f, 1.0f, fr));
            }
            float k = smoothstep(-1.0f, 0.9f, py);
            float3 sc = th.sunBottom * (1.0f - k) + th.sunTop * k;
            // soft halo
            // soft halo, continuous under the disc's edge so there's no dark seam
            float halo = std::exp(-std::max(r - 1.0f, 0.0f) * 3.0f);
            col += th.sunBottom * halo * 0.35f * (1.0f - inside);
            // in the reflection map the sun is toned down: mirrored in a glass cube at full
            // strength it would flood the icon behind it
            float glowK = studio ? 0.3f : 1.0f;
            col = col * (1.0f - inside) + sc * th.sunGlow * glowK * inside;
        }
    }

    if (studio) {
        float S = th.softboxIntensity;
        Softbox boxes[] = {
            { normalize(float3{ -0.35f, 0.7f, 0.62f }), 0.42f, 0.24f, S },          // key, above-left behind viewer
            { normalize(float3{ -0.9f, 0.12f, 0.42f }), 0.06f, 0.55f, S * 0.8f },    // vertical strip, left
            { normalize(float3{ 0.92f, 0.18f, 0.35f }), 0.07f, 0.5f, S * 0.7f },     // vertical strip, right
            { normalize(float3{ 0.0f, 1.0f, 0.0f }), 0.55f, 0.3f, S * 0.45f },       // overhead
            { normalize(float3{ 0.25f, 0.2f, 1.0f }), 0.5f, 0.05f, S * 0.55f },      // horizontal strip in front
        };
        for (auto const& b : boxes) col += float3(b.intensity) * softboxMask(d, b);
    }
    return col;
}

Texture* makeEquirect(Engine& engine, Theme const& th, bool studio, int w, float gain = 1.0f) {
    int h = w / 2;
    size_t n = size_t(w) * h;
    auto* data = static_cast<half4*>(std::malloc(n * sizeof(half4)));
    for (int y = 0; y < h; ++y) {
        float theta = (y + 0.5f) / h * kPi;
        for (int x = 0; x < w; ++x) {
            float phi = (x + 0.5f) / w * 2.0f * kPi;
            float3 d{ std::sin(theta) * std::sin(phi), std::cos(theta), -std::sin(theta) * std::cos(phi) };
            float3 c = skyRadiance(d, th, studio) * gain;
            data[size_t(y) * w + x] = half4(c.x, c.y, c.z, 1.0f);
        }
    }
    int levels = 1;
    for (int m = w; m > 1; m >>= 1) ++levels;
    Texture* tex = Texture::Builder()
                       .width(w)
                       .height(h)
                       .levels(uint8_t(levels))
                       .format(Texture::InternalFormat::RGBA16F)
                       .sampler(Texture::Sampler::SAMPLER_2D)
                       .usage(Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE)
                       .build(engine);
    tex->setImage(engine, 0,
                  Texture::PixelBufferDescriptor(data, n * sizeof(half4), Texture::Format::RGBA, Texture::Type::HALF, 1,
                                                 0, 0, 0, [](void* b, size_t, void*) { std::free(b); }));
    tex->generateMipmaps(engine);
    return tex;
}

} // namespace

void Environment::create(Gfx& gfx, Theme const& th) {
    Engine& engine = gfx.engine();
    Texture* studioEq = makeEquirect(engine, th, true, 1024);
    // The skybox is drawn at the IndirectLight's intensity (Filament ignores Skybox::intensity
    // once an IBL is set), so the backdrop gets its own, brighter copy of the sky.
    Texture* skyEq = makeEquirect(engine, th, false, 3072, 2.0f);
    Texture* irrEq = makeEquirect(engine, th, false, 256);
    {
        IBLPrefilterContext ctx(engine);
        IBLPrefilterContext::EquirectangularToCubemap toCube(ctx);
        IBLPrefilterContext::SpecularFilter specular(ctx);
        IBLPrefilterContext::IrradianceFilter irradiance(ctx);

        Texture* studioCube = toCube(studioEq);
        mReflections = specular(studioCube);
        // The backdrop gets a high-resolution cubemap so details (the retro sun) stay crisp.
        mSkyCube = Texture::Builder()
                       .width(1024)
                       .height(1024)
                       .levels(1)
                       .format(Texture::InternalFormat::RGBA16F)
                       .sampler(Texture::Sampler::SAMPLER_CUBEMAP)
                       .usage(Texture::Usage::SAMPLEABLE | Texture::Usage::COLOR_ATTACHMENT)
                       .build(engine);
        toCube(skyEq, mSkyCube);
        // Diffuse light comes from the open sky only; the studio panels would flatten everything.
        Texture* irrCube = toCube(irrEq);
        mIrradiance = irradiance(IBLPrefilterContext::IrradianceFilter::Options{}, irrCube);
        engine.destroy(irrCube);
        engine.destroy(studioCube);
    }
    engine.destroy(studioEq);
    engine.destroy(skyEq);
    engine.destroy(irrEq);

    mIbl = IndirectLight::Builder()
               .reflections(mReflections)
               .irradiance(mIrradiance)
               .intensity(th.iblIntensity)
               .build(engine);
    mSkybox = Skybox::Builder().environment(mSkyCube).showSun(false).build(engine);

    mSun = utils::EntityManager::get().create();
    LightManager::ShadowOptions so;
    so.mapSize = 2048;
    so.shadowCascades = 3;
    so.cascadeSplitPositions[0] = 0.18f;
    so.cascadeSplitPositions[1] = 0.38f;
    so.cascadeSplitPositions[2] = 0.65f;
    so.shadowFar = 140.0f * kDepthScale;
    so.stable = true;
    so.normalBias = 1.2f;
    LightManager::Builder(LightManager::Type::SUN)
        .color({ th.sunColor.x, th.sunColor.y, th.sunColor.z })
        .intensity(th.sunIntensity)
        .direction(th.sunDirection)
        .sunAngularRadius(2.2f)
        .castShadows(true)
        .shadowOptions(so)
        .build(engine, mSun);
    gfx.scene().addEntity(mSun);
}

void Environment::destroy(Gfx& gfx) {
    Engine& e = gfx.engine();
    gfx.scene().remove(mSun);
    e.getLightManager().destroy(mSun);
    utils::EntityManager::get().destroy(mSun);
    e.destroy(mIbl);
    e.destroy(mSkybox);
    e.destroy(mReflections);
    e.destroy(mIrradiance);
    e.destroy(mSkyCube);
}

} // namespace fd
