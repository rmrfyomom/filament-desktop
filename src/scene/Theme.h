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
    float3 groundBounce;
    float3 sunColor;
    float sunIntensity;       // directional light, relative units (camera exposure = 1)
    float iblIntensity;
    float3 sunDirection;      // direction the light travels
    float3 fogColor;
    float softboxIntensity;   // studio panels baked into the reflection map

    // Background landscape
    float3 duneLow, duneHigh;
    float4 shapeColors[6];    // rgb + roughness

    // Chrome (top bar, dock)
    float3 frostTint;
    float frostRoughness;
    float frostTransmission;
    float4 textPrimary;       // sRGB, used by the rasterizer
    float4 textSecondary;
    float3 accent;                 // selection / active state colour (white in the light theme)
    float3 gridColor;              // cell lines on the ground
    float3 groundNear;             // ground colour close to the viewer
    float3 pillColor, pillActiveColor;
    float4 pillActiveText;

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
    static Theme dark() { Theme t = light(); t.kind = Kind::Dark; return t; }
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
    // White takes most of the picture; it grades up into a clear cyan day sky.
    t.skyZenith = hex(0x1fa3f0);
    t.skyMid = hex(0x8fd6ff);
    t.skyHorizon = hex(0xffffff);
    t.groundBounce = hex(0xf4f8fb);
    t.sunColor = hex(0xfff1df);
    t.sunIntensity = 2.0f;
    t.iblIntensity = 0.62f;
    t.sunDirection = normalize(float3{ 0.55f, -0.62f, -0.56f });
    t.fogColor = hex(0xf7fbff);
    t.softboxIntensity = 20.0f;

    t.duneLow = hex(0xf6f9fc);
    t.duneHigh = hex(0xffffff);
    t.gridColor = hex(0x8fcff5);
    t.groundNear = hex(0x5eb4ee);
    t.shapeColors[0] = { hex(0xff9eb5), 0.25f };   // rose
    t.shapeColors[1] = { hex(0x9fd8ff), 0.15f };   // sky
    t.shapeColors[2] = { hex(0xb9a6ff), 0.3f };    // lilac
    t.shapeColors[3] = { hex(0xffd48a), 0.2f };    // butter
    t.shapeColors[4] = { hex(0x9ff0d0), 0.25f };   // mint
    t.shapeColors[5] = { hex(0xfffaf5), 0.1f };    // pearl

    t.frostTint = hex(0xfbf8ff);
    t.frostRoughness = 0.42f;
    t.frostTransmission = 0.6f;
    t.textPrimary = { 0.10f, 0.10f, 0.13f, 1.0f };
    t.textSecondary = { 0.25f, 0.25f, 0.30f, 0.85f };
    t.pillColor = hex(0xf2f0f7);
    t.accent = float3(1.0f);
    t.pillActiveColor = t.accent;
    t.pillActiveText = t.textPrimary;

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

} // namespace fd
