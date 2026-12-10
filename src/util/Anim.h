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
inline float easeOutExpo(float t) { t = clamp01(t); return t >= 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * t); }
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
// A timed transition with an easing curve. Retargeting mid-way starts the new transition
// from wherever the value currently is, so it never jumps.
struct Tween {
    float value = 0, from = 0, to = 0;
    float elapsed = 0, duration = 0.6f;
    float (*ease)(float) = easeOutExpo;
    Tween(float v = 0, float dur = 0.6f) : value(v), from(v), to(v), elapsed(dur), duration(dur) {}
    void set(float target) {
        if (target == to) return;
        from = value;
        to = target;
        elapsed = 0;
    }
    void update(float dt) {
        elapsed = std::min(elapsed + dt, duration);
        value = from + (to - from) * ease(duration > 0 ? elapsed / duration : 1.0f);
    }
};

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
