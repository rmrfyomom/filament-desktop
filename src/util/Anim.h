#pragma once

#include <algorithm>
#include <cmath>

namespace fd {

constexpr float kPi = 3.14159265358979f;

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float smoothstep(float e0, float e1, float x) {
    float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
inline float easeOutCubic(float t) { t = clamp01(t); float u = 1.0f - t; return 1.0f - u * u * u; }
inline float easeInOutCubic(float t) {
    t = clamp01(t);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}
inline float easeOutBack(float t, float s = 1.6f) {
    t = clamp01(t) - 1.0f;
    return t * t * ((s + 1.0f) * t + s) + 1.0f;
}

// Damped spring integrated with fixed sub-steps; stable for any frame time.
struct Spring {
    float value = 0.0f;
    float target = 0.0f;
    float velocity = 0.0f;
    float stiffness = 220.0f;
    float damping = 26.0f;

    Spring() = default;
    explicit Spring(float v, float k = 220.0f, float d = 26.0f)
        : value(v), target(v), stiffness(k), damping(d) {}

    void snap(float v) { value = target = v; velocity = 0.0f; }
    void kick(float v) { velocity += v; }

    float update(float dt) {
        const float step = 1.0f / 240.0f;
        while (dt > 0.0f) {
            float h = std::min(dt, step);
            float a = stiffness * (target - value) - damping * velocity;
            velocity += a * h;
            value += velocity * h;
            dt -= h;
        }
        return value;
    }
    bool settled(float eps = 1e-3f) const {
        return std::abs(target - value) < eps && std::abs(velocity) < eps;
    }
};

// Frame-rate independent exponential approach.
inline float approach(float current, float target, float rate, float dt) {
    return target + (current - target) * std::exp(-rate * dt);
}

} // namespace fd
