#pragma once

#include <math/vec2.h>
#include <math/vec3.h>

#include <cmath>

namespace fd {

// World scale: 1 logical point on the z = 0 plane is 0.01 world units.
constexpr float kUnitsPerPt = 0.01f;

// Maps between the compositor's logical screen space (points, origin top-left) and the 3D
// world. The camera sits on +Z looking at the origin; its distance is chosen so the z = 0
// plane exactly fills the output. Objects at depth z are scaled by scaleAt(z) so they keep
// the same on-screen footprint wherever they are in depth.
struct Screen {
    float wPt = 1440, hPt = 900;
    float dpr = 2.0f;
    float fovDeg = 30.0f;
    float distance = 16.8f;

    void update(float w, float h, float density) {
        wPt = w;
        hPt = h;
        dpr = density;
        distance = (hPt * kUnitsPerPt * 0.5f) / std::tan(fovDeg * 0.5f * 3.14159265f / 180.0f);
    }
    float scaleAt(float z) const { return (distance - z) / distance; }
    filament::math::float3 toWorld(float x, float y, float z) const {
        float s = scaleAt(z) * kUnitsPerPt;
        return { (x - wPt * 0.5f) * s, (hPt * 0.5f - y) * s, z };
    }
    filament::math::float2 toScreen(filament::math::float3 p) const {
        float s = scaleAt(p.z) * kUnitsPerPt;
        return { p.x / s + wPt * 0.5f, hPt * 0.5f - p.y / s };
    }
    filament::math::float3 cameraPos() const { return { 0, 0, distance }; }
};

} // namespace fd
