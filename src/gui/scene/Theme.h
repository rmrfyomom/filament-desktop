#pragma once

#include <algorithm>
#include <cmath>
#include <math/vec2.h>
#include <math/vec3.h>
#include <math/vec4.h>

namespace fd {

using filament::math::float2;
using filament::math::float3;
using filament::math::float4;

// Camera exposure (a plain multiplier): everything lit or drawn from the sky is scaled by it.
constexpr float kExposure = 1.15f;

// Every colour and lighting value the scene uses lives here, so a dark theme is a matter of
// providing another Theme instance (see Theme::dark()). Colours are linear RGB unless noted.
struct Theme {
    enum class Kind { Light, Dark };
    Kind kind = Kind::Light;

    // Environment / sky
    float3 skyZenith;
    float3 skyMid;            // between horizon and zenith, keeps the gradient from going grey
    float3 skyHorizon;
    float2 horizonBand;       // where the horizon colour gives way to the middle one (sky "t")
    float3 groundBounce;
    float3 sunColor;
    float sunIntensity;       // directional light, relative units (camera exposure = 1)
    float iblIntensity;
    float3 sunDirection;      // direction the light travels
    float3 fogColor;
    float fogOpacity;         // maximum fog opacity
    float fogDensity;         // multiplier on the base fog density
    bool fogOnSky = true;     // false: the fog stops short of the sky (keeps a night sky dark)
    float softboxIntensity;   // studio panels baked into the reflection map
    float3 hazeColor;         // glow on the horizon ahead of the viewer
    float hazeStrength;
    bool underwater = false;  // the sky is seen from under the water surface (light theme)
    float viewPitch = 0.0f;   // the landscape is seen looking up by this much (radians)
    float3 sunSpot{ 0.0f };   // where the sun is seen (towards it; 0 = along the light)

    // Background landscape
    float3 duneLow, duneHigh;
    float sandAmount;         // sand texture on the ground (sea floor) ...
    float3 sandFar;           // ... turning this blue in the distance
    float caustics;           // sunlight caustics on the ground (sea floor)
    float3 causticColor;
    float3 bubbleTint;
    int bubbles;              // rising air bubbles (0 = none)

    // Chrome (top bar, dock)
    float3 frostTint;
    float frostRoughness;
    float frostTransmission;
    float4 textPrimary;       // sRGB, used by the rasterizer
    float4 textSecondary;
    float3 accent;                 // selection / active state colour (white in the light theme)
    float3 groundNear;             // ground colour close to the viewer
    float3 pillColor, pillActiveColor;
    float4 pillActiveText;
    float4 tooltipBg;              // sRGB

    // Windows
    float3 windowBody, windowTitle, windowEdge;
    float3 shadowColor;
    float shadowOpacity;

    // Glass cubes
    float3 glassTint;
    float glassIor;
    float3 glassRim;
    float3 glassGlow;
    float glassClarity, glassMilk;   // white glass: transmission and body glow
    float3 shelfColor;
    float3 runningDot;

    // Sunset (dark theme): a desert of contour-line dunes under a striped sun. Painted rather
    // than lit, so its colours are the ones seen on screen (linear, before display encoding;
    // see sceneColorFor()). Positions are in view tangent units from the centre of the screen
    // (x right, y up), so the picture keeps its layout at any output size.
    struct Sunset {
        bool enabled = false;
        float2 sun{ 0.0f };            // centre of the sun's disc
        float sunRadius = 0.0f;
        float3 sunTop, sunBottom;      // the disc's gradient ...
        float3 sunStripe;              // ... and the bands across it:
        float stripeTop = 0.0f;        // the first (in disc radii above the centre) ...
        float stripePeriod = 0.0f;     // ... then one every this much, each wider:
        float2 stripeWidth{ 0.0f };    // width of the first, growth per radius further down
        // the glow around the sun, as reflections see it (on screen it is the reference
        // picture's own sky, assets/textures/sunset_sky.png): colour by elliptical distance
        float glowAspect = 1.0f;       // the glow is this much wider than tall
        static constexpr int kGlowStops = 18;
        float2 glow[kGlowStops];       // (distance, colour as 0xRRGGBB in a float)
        float3 glowAt(float distance) const;   // display colour
        float3 star, sparkle;          // star dots and four-pointed sparkles
        // the dunes: rows of lines `lineSpacing` (a fraction of their distance) apart, coloured
        // by how far to the side of the sun they are (gold in front of it, then coral, pink,
        // magenta)
        float3 lineColors[4];
        float3 lineStops;              // horizontal tangent where each next colour is reached
        float lineSpacing = 0.03f;
        float4 lineLight;              // base, towards the sun, rim, rim power
        float duneSpeed = 0.0f;        // the near sand rolls towards the viewer this fast (units/s)
    } sunset;

    static Theme light();
    static Theme dark();
};

inline float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
inline float3 hex(unsigned rgb) {
    return { srgbToLinear(((rgb >> 16) & 0xff) / 255.0f), srgbToLinear(((rgb >> 8) & 0xff) / 255.0f),
             srgbToLinear((rgb & 0xff) / 255.0f) };
}

inline float3 Theme::Sunset::glowAt(float e) const {
    for (int i = 1; i < kGlowStops; ++i) {
        if (e > glow[i].x) continue;
        float k = std::max(e - glow[i - 1].x, 0.0f) / (glow[i].x - glow[i - 1].x);
        return hex(unsigned(glow[i - 1].y)) * (1.0f - k) + hex(unsigned(glow[i].y)) * k;
    }
    return hex(unsigned(glow[kGlowStops - 1].y));
}

// The scene-linear colour that comes out as `display` (linear sRGB, before display encoding)
// after the PBR Neutral tone mapper, which Filament applies in Rec.2020. Lets painted parts of
// the scene hit exact colours. Bright, saturated colours the tone mapper can't reach (it
// whitens highlights) keep their hue and come out a little darker instead.
inline float3 sceneColorFor(float3 displaySrgb) {
    auto mul = [](float const (&m)[9], float3 c) {
        return float3{ m[0] * c.x + m[1] * c.y + m[2] * c.z, m[3] * c.x + m[4] * c.y + m[5] * c.z,
                       m[6] * c.x + m[7] * c.y + m[8] * c.z };
    };
    static constexpr float kSrgbTo2020[9] = { 0.627404f, 0.329283f, 0.043313f, 0.069097f, 0.919540f,
                                              0.011362f, 0.016391f, 0.088013f, 0.895595f };
    static constexpr float k2020ToSrgb[9] = { 1.660491f, -0.587641f, -0.072850f, -0.124550f, 1.132900f,
                                              -0.008349f, -0.018151f, -0.100579f, 1.118730f };
    float3 display = mul(kSrgbTo2020, displaySrgb);
    constexpr float kStart = 0.8f - 0.04f, kDesat = 0.15f, kD = 1.0f - kStart;
    // the highlight compression: the peak that compresses to np, and how much it whitens
    auto peakFor = [&](float np) { return kD * kD / (1.0f - np) + kStart - kD; };
    auto whiten = [&](float np) { return 1.0f - 1.0f / (kDesat * (peakFor(np) - np) + 1.0f); };
    float3 o = min(max(display, float3(0.0f)), float3(0.985f));
    float np = std::max(o.x, std::max(o.y, o.z));
    float3 y = o;
    if (np >= kStart) {
        // reachable when the smallest channel is at least the white mixed in; if it isn't,
        // the largest scale (by bisection) at which it is
        float lowest = std::min(o.x, std::min(o.y, o.z));
        if (lowest < whiten(np) * np) {
            float lo = 0.0f, hi = 1.0f;
            for (int i = 0; i < 30; ++i) {
                float k = 0.5f * (lo + hi);
                bool ok = np * k < kStart || lowest * k >= whiten(np * k) * np * k;
                (ok ? lo : hi) = k;
            }
            o *= lo;
            np *= lo;
        }
        if (np >= kStart) {
            float g = whiten(np);
            y = max((o - g * np) / (1.0f - g) * (peakFor(np) / np), float3(0.0f));
        } else {
            y = o;
        }
    }
    // undo the shadow offset (subtracted from every channel, it depends on the smallest), but
    // not right next to black: there it grows steeply, and the tone mapper (evaluated through a
    // lookup table) doesn't take it back exactly, which would turn black into grey
    float mo = std::min(y.x, std::min(y.y, y.z));
    float m = mo < 0.04f ? std::sqrt(std::max(mo, 0.0f) / 6.25f) : mo + 0.04f;
    float k = std::clamp((mo - 0.0003f) / (0.003f - 0.0003f), 0.0f, 1.0f);
    return max(mul(k2020ToSrgb, y + float3((m - mo) * k * k * (3.0f - 2.0f * k))), float3(0.0f));
}

inline Theme Theme::light() {
    Theme t;
    t.kind = Kind::Light;
    // Under water on a sunny day (Frutiger Aero): bright, sunlit azure water above deepening
    // into marine blue towards the horizon, a sandy floor with dancing caustics, air bubbles
    // rising.
    t.underwater = true;
    t.viewPitch = 0.09f;              // looking up a little, towards the light
    t.sunSpot = normalize(float3{ 0.0f, 0.42f, -1.0f });   // just above the top edge, behind the surface
    t.skyZenith = hex(0x9be0ff);      // the sunlit surface overhead ...
    t.skyMid = hex(0x1189d8);         // ... clear azure water ...
    t.skyHorizon = hex(0x0852a4);     // ... deepening into marine blue ahead
    t.horizonBand = { 0.0f, 0.6f };
    t.groundBounce = hex(0xe2cf9f);
    t.sunColor = hex(0xfff4dc);
    t.sunIntensity = 1.15f;
    t.iblIntensity = 0.55f;
    t.sunDirection = normalize(float3{ 0.0f, -0.6f, 0.8f });   // overhead, slightly ahead: rays fan down into view
    t.fogColor = hex(0x0a62b2);
    t.fogOpacity = 0.75f;
    t.fogDensity = 1.5f;
    t.fogOnSky = false;
    t.softboxIntensity = 20.0f;
    t.hazeColor = hex(0xcdeaff);      // (also the colour of the light rays)
    t.hazeStrength = 0.08f;

    t.duneLow = hex(0xb3a88f);        // pale sand, cooled a little by the water
    t.duneHigh = hex(0xcfc6ae);
    t.caustics = 1.2f;
    t.sandAmount = 1.0f;
    t.sandFar = hex(0x2a8ccb);
    t.causticColor = hex(0xe8f5ff);
    t.bubbleTint = float3(1.0f);
    t.bubbles = 26;
    t.groundNear = hex(0xbdb39a);

    t.frostTint = hex(0xfbf8ff);
    t.frostRoughness = 0.42f;
    t.frostTransmission = 0.6f;
    t.textPrimary = { 0.10f, 0.10f, 0.13f, 1.0f };
    t.textSecondary = { 0.25f, 0.25f, 0.30f, 0.85f };
    t.pillColor = hex(0xf2f0f7);
    t.accent = float3(1.0f);
    t.pillActiveColor = t.accent;
    t.pillActiveText = t.textPrimary;
    t.tooltipBg = { 1.0f, 1.0f, 1.0f, 0.82f };

    t.windowBody = hex(0xffffff);
    t.windowTitle = hex(0xe6e3ee);
    t.windowEdge = hex(0xd9d6e2);
    t.shadowColor = hex(0x2a2140);
    t.shadowOpacity = 0.42f;

    t.glassTint = hex(0xfbfaff);
    t.glassIor = 1.33f;
    t.glassRim = float3(1.1f);
    t.shelfColor = hex(0xf3f0fa);
    t.glassGlow = t.accent;
    t.glassClarity = 0.95f;
    t.glassMilk = 0.0f;
    t.runningDot = hex(0x2b2b38);
    return t;
}

// Sunset in the desert: a black sky full of stars, a striped sun setting behind dunes drawn
// as contour lines, and a hot pink glow around it. Matched to the theme's design picture
// (1640x959); its pixel positions are converted with kRefPx below.
inline Theme Theme::dark() {
    // pixels per tangent unit in the reference picture: 959 px high, 30 degree field of view
    constexpr float kRefPx = 479.5f / 0.267949f;
    auto at = [&](float px, float py) { return float2{ (px - 820.0f) / kRefPx, (479.5f - py) / kRefPx }; };

    Theme t = light();
    t.kind = Kind::Dark;
    t.underwater = false;
    t.viewPitch = 92.5f / kRefPx;     // the horizon sits a little below the middle of the screen
    t.sunSpot = float3(0.0f);
    t.skyZenith = hex(0x000000);
    t.skyMid = hex(0x2a0820);
    t.skyHorizon = hex(0xc8285a);
    t.horizonBand = { 0.0f, 0.22f };
    t.groundBounce = hex(0x000000);
    t.sunColor = hex(0xff8a78);       // the light on the dock and windows: the low sun, coral
    t.sunIntensity = 0.8f;
    t.iblIntensity = 0.5f;
    t.fogColor = hex(0x000000);
    t.fogOpacity = 0.0f;              // painted colours: no fog over them
    t.fogDensity = 1.0f;
    t.fogOnSky = false;
    t.softboxIntensity = 14.0f;
    t.hazeColor = hex(0xfc4e61);
    t.hazeStrength = 0.0f;

    Sunset& s = t.sunset;
    s.enabled = true;
    s.sun = at(800.5f, 566.0f);
    s.sunRadius = 117.0f / kRefPx;
    s.sunTop = hex(0xfeecb8);         // pale cream ...
    s.sunBottom = hex(0xfdd894);      // ... warming towards the horizon
    s.sunStripe = hex(0xdc5a32);      // orange bands
    s.stripeTop = 0.80f;
    s.stripePeriod = 8.3f / 117.0f;
    s.stripeWidth = { 0.5f / 117.0f, 0.05f };
    s.glowAspect = 3.3f;
    const float2 glow[Sunset::kGlowStops] = {
        { 0, 0xff7a70 },   { 30, 0xfd5463 },  { 40, 0xfc4e61 },  { 47, 0xf74461 },  { 62, 0xe03358 },
        { 80, 0xcc2857 },  { 103, 0x9e1948 }, { 122, 0x85143d }, { 140, 0x6c1237 }, { 166, 0x5e102f },
        { 184, 0x450e28 }, { 205, 0x350b24 }, { 229, 0x29091e }, { 262, 0x1d0617 }, { 291, 0x10040f },
        { 340, 0x060106 }, { 390, 0x020002 }, { 430, 0x000000 },
    };
    for (int i = 0; i < Sunset::kGlowStops; ++i) s.glow[i] = { glow[i].x / kRefPx, glow[i].y };
    s.star = hex(0xfbe9ee);
    s.sparkle = hex(0xfffbe0);
    s.lineColors[0] = hex(0xecaa7c);  // gold, in front of the sun
    s.lineColors[1] = hex(0xf4897d);  // coral
    s.lineColors[2] = hex(0xff7496);  // pink
    s.lineColors[3] = hex(0xe14382);  // magenta, out to the sides
    s.lineStops = { 160.0f / kRefPx, 400.0f / kRefPx, 700.0f / kRefPx };
    s.lineSpacing = 0.0135f;
    s.lineLight = { 0.12f, 0.3f, 0.8f, 4.0f };
    s.duneSpeed = 2.5f;

    t.duneLow = hex(0x000000);
    t.duneHigh = hex(0x000000);
    t.groundNear = hex(0x000000);
    t.caustics = 0.0f;
    t.sandAmount = 0.0f;
    t.sandFar = float3(0.0f);
    t.bubbles = 0;

    t.textPrimary = { 1.0f, 1.0f, 1.0f, 1.0f };
    t.textSecondary = { 0.78f, 0.74f, 0.84f, 0.85f };
    t.accent = hex(0xff2a6d);
    t.pillActiveColor = t.accent;
    t.pillActiveText = { 1.0f, 1.0f, 1.0f, 1.0f };
    t.tooltipBg = { 0.0f, 0.0f, 0.0f, 0.82f };

    t.windowBody = hex(0x000000);
    t.windowTitle = hex(0x0b0a10);
    t.windowEdge = hex(0x1c1a24);
    t.shadowColor = hex(0x000000);

    t.glassGlow = t.accent;
    t.runningDot = hex(0xf2f0f7);
    return t;
}

} // namespace fd
