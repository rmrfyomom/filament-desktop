#pragma once

#include <cmath>
#include <math/vec3.h>
#include <math/vec4.h>

namespace fd {

using filament::math::float3;
using filament::math::float4;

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
    bool retroSun = false;    // striped sunset disc on the horizon (dark theme)
    float3 sunTop, sunBottom; // its gradient (linear, HDR multiplier applied separately)
    float sunGlow;
    float sunRadius;          // angular, radians-ish (tangent units)
    float sunElevation;
    float stars;              // brightness of the star field (0 = none)
    bool underwater = false;  // the sky is seen from under the water surface (light theme)
    float viewPitch = 0.0f;   // the landscape is seen looking up by this much (radians)
    float3 sunSpot{ 0.0f };   // where the sun is seen (towards it; 0 = along the light)

    // Background landscape
    float3 duneLow, duneHigh;
    float sandAmount;         // sand texture on the ground (sea floor) ...
    float3 sandFar;           // ... turning this blue in the distance
    float caustics;           // sunlight caustics on the ground (sea floor)
    float3 causticColor;
    float gridAmount;         // ground grid (0 = none)
    float roadSpeed;          // ground scroll speed, as if driving (0 = still)
    float3 mountainFill, mountainEdge;
    float mountainGlow;       // 0 = no mountains
    float3 bubbleTint;
    int bubbles;              // rising air bubbles (0 = none)

    // Chrome (top bar, dock)
    float3 frostTint;
    float frostRoughness;
    float frostTransmission;
    float4 textPrimary;       // sRGB, used by the rasterizer
    float4 textSecondary;
    float3 accent;                 // selection / active state colour (white in the light theme)
    float3 gridColor;              // cell lines on the ground, far away
    float3 gridNearColor;          // ... and close to the viewer
    float gridGlow;                // emissive strength of the lines (0 = painted, >0 = neon)
    float groundSheen;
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

    static Theme light();
    // Placeholder for the dark variant: the structure is ready, values are TBD.
    static Theme dark();
};

inline float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
inline float3 hex(unsigned rgb) {
    return { srgbToLinear(((rgb >> 16) & 0xff) / 255.0f), srgbToLinear(((rgb >> 8) & 0xff) / 255.0f),
             srgbToLinear((rgb & 0xff) / 255.0f) };
}

inline Theme Theme::light() {
    Theme t;
    t.kind = Kind::Light;
    // Under water on a sunny day (Frutiger Aero): bright, sunlit water above fading to deeper
    // blue towards the horizon, a sandy floor with dancing caustics, air bubbles rising.
    t.underwater = true;
    t.viewPitch = 0.09f;              // looking up a little, towards the light
    t.sunSpot = normalize(float3{ 0.0f, 0.42f, -1.0f });   // just above the top edge, behind the surface
    t.skyZenith = hex(0x8fdcec);      // the sunlit surface overhead ...
    t.skyMid = hex(0x2296b6);         // ... clear teal-cyan water ...
    t.skyHorizon = hex(0x0f6688);     // ... deepening into blue-teal murk ahead
    t.horizonBand = { 0.0f, 0.6f };
    t.groundBounce = hex(0xe2cf9f);
    t.sunColor = hex(0xfff4dc);
    t.sunIntensity = 1.15f;
    t.iblIntensity = 0.55f;
    t.sunDirection = normalize(float3{ 0.0f, -0.6f, 0.8f });   // overhead, slightly ahead: rays fan down into view
    t.fogColor = hex(0x16789a);
    t.fogOpacity = 0.75f;
    t.fogDensity = 1.5f;
    t.fogOnSky = false;
    t.softboxIntensity = 20.0f;
    t.hazeColor = hex(0xc8f6ff);      // (also the colour of the light rays)
    t.hazeStrength = 0.08f;
    t.sunGlow = 0.0f;
    t.sunRadius = 0.0f;
    t.sunElevation = 0.0f;
    t.stars = 0.0f;

    t.duneLow = hex(0xb3a88f);        // pale sand, cooled a little by the water
    t.duneHigh = hex(0xcfc6ae);
    t.caustics = 1.2f;
    t.sandAmount = 1.0f;
    t.sandFar = hex(0x2f9fb4);
    t.causticColor = hex(0xe6fbff);
    t.gridAmount = 0.0f;
    t.roadSpeed = 0.0f;
    t.mountainFill = float3(0.0f);
    t.mountainEdge = float3(0.0f);
    t.mountainGlow = 0.0f;
    t.bubbleTint = float3(1.0f);
    t.bubbles = 26;
    t.gridColor = hex(0x8fcff5);
    t.gridNearColor = t.gridColor;
    t.gridGlow = 0.0f;
    t.groundSheen = 0.0f;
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

// Retrowave night: pure black, a striped sunset on the horizon, a neon grid running towards
// it, and purple / hot pink / yellow as the colours.
inline Theme Theme::dark() {
    Theme t = light();
    t.kind = Kind::Dark;
    t.underwater = false;
    t.viewPitch = 0.0f;
    t.skyZenith = hex(0x040824);      // deep navy, full of stars
    t.skyMid = hex(0x16145e);         // indigo
    t.skyHorizon = hex(0xff1fb8);     // a thin hot-magenta band on the horizon
    t.horizonBand = { 0.0f, 0.22f };
    t.groundBounce = hex(0x000000);
    t.sunColor = hex(0xb05cff);
    t.sunIntensity = 0.8f;
    t.iblIntensity = 0.5f;
    t.fogColor = hex(0x4a1268);
    t.fogOpacity = 0.75f;
    t.fogDensity = 1.0f;
    t.fogOnSky = false;
    t.softboxIntensity = 14.0f;
    t.hazeColor = hex(0xff2bd6);
    t.hazeStrength = 0.07f;
    t.retroSun = true;
    t.sunTop = hex(0xffa51f);         // orange ...
    t.sunBottom = hex(0xff2bd6);      // ... to hot pink
    t.sunGlow = 2.2f;
    t.sunRadius = 0.068f;
    t.sunElevation = 0.022f;          // sinking into the ground
    t.stars = 1.0f;

    t.duneLow = hex(0x06051a);
    t.duneHigh = hex(0x06051a);
    t.groundNear = hex(0x030212);
    t.caustics = 0.0f;
    t.sandAmount = 0.0f;
    t.sandFar = float3(0.0f);
    t.gridAmount = 1.0f;
    t.gridColor = hex(0xff3fd2);      // pink towards the horizon
    t.gridNearColor = hex(0xa13bff);  // violet up close
    t.gridGlow = 2.2f;
    t.groundSheen = 0.0f;
    t.roadSpeed = 9.0f;
    t.mountainFill = hex(0x0a0c30);
    t.mountainEdge = hex(0x3d7dff);
    t.mountainGlow = 2.0f;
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
