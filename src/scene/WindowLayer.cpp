#include "scene/WindowLayer.h"

#include "compositor/ClientBackend.h"
#include "scene/Dock.h"

#include <filament/Texture.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace filament;

namespace fd {
namespace {

constexpr float kThick = 0.14f;
constexpr float kRadius = 0.10f;
constexpr bool kWindowShadow = false;
constexpr float kButtonR = 6.0f;
constexpr float kButtonX0 = 18.0f;
constexpr float kButtonStep = 20.0f;
constexpr float kOpenTime = 0.5f;
constexpr float kCloseTime = 0.38f;
constexpr float kSourceZ = 3.0f;

const unsigned kButtonColors[3] = { 0xff5f57, 0xfebc2e, 0x28c840 };
const char* kButtonGlyphs[3] = { "xmark", "minus", "plus" };

} // namespace

void WindowLayer::setTheme(Theme const& theme) {
    mTheme = theme;
    for (auto& [id, v] : mViews) {
        v.miSlab->setParameter("bodyColor", theme.windowBody);
        v.miSlab->setParameter("titleColor", theme.windowTitle);
        v.miSlab->setParameter("edgeColor", theme.windowEdge);
    }
}

void WindowLayer::create(Gfx& gfx, Theme const& theme, ClientBackend* backend) {
    mTheme = theme;
    mBackend = backend;
}

WindowLayer::View& WindowLayer::createView(Gfx& gfx, Window const& w, Dock const& dock) {
    View& v = mViews[w.id];
    v.id = w.id;
    v.appId = w.appId;
    v.workspace = w.workspace;
    float k = kUnitsPerPt;

    v.root = gfx.createGroup();
    v.miSlab = gfx.instance(Mat::Window);
    v.miSlab->setParameter("content", gfx.whiteTexture(), gfx.sampler(false));
    v.miSlab->setParameter("hasContent", 0.0f);
    v.miSlab->setParameter("bodyColor", mTheme.windowBody);
    v.miSlab->setParameter("titleColor", mTheme.windowTitle);
    v.miSlab->setParameter("edgeColor", mTheme.windowEdge);
    v.miSlab->setParameter("titleHeight", kTitleH * k);
    v.box.create(gfx.engine(), float2{ w.rect.w * k * 0.5f, w.rect.h * k * 0.5f }, kRadius, kThick, 10);
    v.slab = gfx.createRenderable(v.box.mesh(), v.miSlab, {}, v.root);

    v.miShadow = gfx.instance(Mat::SoftShadow);
    v.shadow = gfx.createRenderable(gfx.quad, v.miShadow, { .priority = 3 }, v.root);
    // The drop shadow looked painted on; windows float without one (kept for themes that want it).
    if (!kWindowShadow) gfx.setVisible(v.shadow, false);

    for (int i = 0; i < 3; ++i) {
        // flat, unlit discs lying on the title bar, like macOS
        v.miBtn[i] = gfx.instance(Mat::Sprite);
        v.miBtn[i]->setParameter("image", gfx.circleTexture(), gfx.sampler(true));
        v.miBtn[i]->setParameter("exposureComp", 1.0f);
        v.buttons[i] = gfx.createRenderable(gfx.quad, v.miBtn[i], {}, v.root);
        v.glyphs[i].create(gfx, v.root);
        v.glyphs[i].setSymbol(gfx, kButtonGlyphs[i], 7.0f, 800, { 0.25f, 0.1f, 0.08f, 0.85f }, mScreen.dpr);
        v.glyphs[i].setOpacity(0.0f);
    }
    v.title.create(gfx, v.root);

    v.x.snap(w.rect.x);
    v.y.snap(w.rect.y);
    v.w.snap(w.rect.w);
    v.h.snap(w.rect.h);
    v.z.snap(1.0f);
    v.anchor = dock.anchorOf(w.appId);
    v.phase = Phase::Opening;
    v.p = 0.0f;
    v.lastX = w.rect.x;
    v.lastY = w.rect.y;
    return v;
}

void WindowLayer::destroyView(Gfx& gfx, View& v) {
    for (auto& g : v.glyphs) g.destroy(gfx);
    v.title.destroy(gfx);
    gfx.destroyEntity(v.root);   // slab, shadow, buttons are children
    v.box.destroy(gfx.engine());
}

Rect WindowLayer::visualRect(View const& v) const {
    float off = (float(v.workspace) - mScroll.value) * (mScreen.wPt + 80.0f);
    return { v.x.value + off, v.y.value, v.w.value, v.h.value };
}

void WindowLayer::update(Gfx& gfx, float t, float dt, WindowManager const& wm, Screen const& screen, Dock const& dock) {
    mScreen = screen;
    float k = kUnitsPerPt;
    float3 cam = screen.cameraPos();
    (void)cam;

    // ---- reconcile with the window manager
    for (WindowId id : wm.stack()) {
        Window const* w = wm.find(id);
        auto it = mViews.find(id);
        View& v = it == mViews.end() ? createView(gfx, *w, dock) : it->second;
        v.workspace = w->workspace;
        if (w->minimized && (v.phase == Phase::Opening || v.phase == Phase::Live || v.phase == Phase::Restoring)) {
            v.phase = Phase::Minimizing;
            v.anchor = dock.anchorOf(v.appId);
        } else if (!w->minimized && (v.phase == Phase::Minimizing || v.phase == Phase::Minimized)) {
            if (!v.visible) { gfx.setVisible(v.root, true); v.visible = true; }
            v.phase = Phase::Restoring;
            v.anchor = dock.anchorOf(v.appId);
        }
    }
    for (auto& [id, v] : mViews) {
        if (!wm.find(id) && v.phase != Phase::Closing) {
            v.phase = Phase::Closing;
            v.anchor = dock.anchorOf(v.appId);
            if (!v.visible) { v.p = 0.0f; }
        }
    }

    mScroll.target = float(wm.workspace());
    mScroll.update(dt);

    // depth by stacking order; compress when there are many windows
    auto const& stack = wm.stack();
    float step = std::min(0.24f, 2.0f / std::max<float>(1.0f, float(stack.size())));

    std::vector<WindowId> dead;
    for (auto& [id, v] : mViews) {
        Window const* w = wm.find(id);

        // presence animation
        switch (v.phase) {
            case Phase::Opening:
            case Phase::Restoring:
                v.p += dt / kOpenTime;
                if (v.p >= 1.0f) { v.p = 1.0f; v.phase = Phase::Live; }
                break;
            case Phase::Closing:
            case Phase::Minimizing:
                v.p -= dt / kCloseTime;
                if (v.p <= 0.0f) {
                    v.p = 0.0f;
                    if (v.phase == Phase::Closing) dead.push_back(id);
                    else { v.phase = Phase::Minimized; gfx.setVisible(v.root, false); v.visible = false; }
                }
                break;
            default: break;
        }
        if (v.phase == Phase::Minimized) continue;

        // geometry follows the WM; snaps while the user drags/resizes
        if (w) {
            v.x.target = w->rect.x;
            v.y.target = w->rect.y;
            v.w.target = w->rect.w;
            v.h.target = w->rect.h;
            if (id == mInteractive) {
                float vx = (w->rect.x - v.x.value) / std::max(dt, 1e-3f);
                float vy = (w->rect.y - v.y.value) / std::max(dt, 1e-3f);
                v.tiltY.target = std::clamp(vx * 0.00035f, -0.35f, 0.35f);
                v.tiltX.target = std::clamp(vy * 0.00035f, -0.3f, 0.3f);
                v.x.snap(w->rect.x);
                v.y.snap(w->rect.y);
                v.w.snap(w->rect.w);
                v.h.snap(w->rect.h);
            } else {
                v.tiltX.target = v.tiltY.target = 0.0f;
            }
            int idx = wm.stackIndex(id);
            v.z.target = 0.25f + float(std::max(idx, 0)) * step;
            v.focus.target = wm.focused() == id ? 1.0f : 0.0f;
        }
        v.x.update(dt);
        v.y.update(dt);
        v.w.update(dt);
        v.h.update(dt);
        v.z.update(dt);
        v.focus.update(dt);
        v.tiltX.update(dt);
        v.tiltY.update(dt);

        float wW = std::max(v.w.value, 60.0f), wH = std::max(v.h.value, 60.0f);
        v.box.resize(gfx.engine(), float2{ wW * k * 0.5f, wH * k * 0.5f });

        // presence easing: a swoop out of (or back into) the app's cube
        bool growing = v.phase == Phase::Opening || v.phase == Phase::Restoring || v.phase == Phase::Live;
        float e = growing ? easeOutBack(v.p, 0.9f) : easeInOutCubic(v.p);
        float ep = clamp01(e);
        Rect r = visualRect(v);
        float cx = lerp(v.anchor.x, r.cx(), ep);
        float cy = lerp(v.anchor.y, r.cy(), ep);
        float z = lerp(kSourceZ, v.z.value, ep);
        float scale = lerp(0.05f, 1.0f, e);
        float swoop = (1.0f - ep);
        float s = screen.scaleAt(z);

        mat4f rot = mat4f::rotation(v.tiltX.value + swoop * 0.5f, float3{ 1, 0, 0 }) *
                    mat4f::rotation(v.tiltY.value - swoop * 0.6f * (v.anchor.x < r.cx() ? 1.0f : -1.0f),
                                    float3{ 0, 1, 0 });
        gfx.setTransform(v.root, mat4f::translation(screen.toWorld(cx, cy, z)) * rot *
                                     mat4f::scaling(float3(s * std::max(scale, 0.001f))));

        // slab material
        float f = clamp01(v.focus.value);
        v.miSlab->setParameter("size", float2{ wW * k, wH * k });
        v.miSlab->setParameter("focus", f);
        if (mBackend) {
            if (Texture* tex = mBackend->contentTexture(id)) {
                v.miSlab->setParameter("content", tex, gfx.sampler(false));
                v.miSlab->setParameter("hasContent", 1.0f);
            }
        }

        // drop shadow (bigger and darker for the focused window)
        float2 rect{ wW * k * 0.5f, wH * k * 0.5f };
        float blur = lerp(0.22f, 0.42f, f);
        float2 quad = rect + float2(blur * 1.6f);
        v.miShadow->setParameter("quadHalf", quad);
        v.miShadow->setParameter("rectHalf", rect);
        v.miShadow->setParameter("radius", kRadius);
        v.miShadow->setParameter("blur", blur);
        v.miShadow->setParameter("opacity", mTheme.shadowOpacity * lerp(0.6f, 1.0f, f) * ep);
        v.miShadow->setParameter("color", mTheme.shadowColor);
        gfx.setTransform(v.shadow, mat4f::translation(float3{ 0, -lerp(6.0f, 14.0f, f) * k, -kThick * 0.5f - 0.05f }) *
                                       mat4f::scaling(float3{ quad.x * 2, quad.y * 2, 1 }));

        // traffic lights
        float frontZ = kThick * 0.5f;
        float by = wH * k * 0.5f - kTitleH * k * 0.5f;
        bool hoverGroup = mHover.id == id &&
                          (mHover.part == Part::Close || mHover.part == Part::Minimize || mHover.part == Part::Zoom);
        v.glyphAlpha.target = hoverGroup ? 1.0f : 0.0f;
        v.glyphAlpha.update(dt);
        for (int i = 0; i < 3; ++i) {
            float3 col = hex(kButtonColors[i]) * f + mTheme.windowEdge * (1.0f - f);
            if (hoverGroup) col = hex(kButtonColors[i]);
            v.miBtn[i]->setParameter("color", float4(col, 1.0f));
            float bx = -wW * k * 0.5f + (kButtonX0 + float(i) * kButtonStep) * k;
            float rr = kButtonR * k;
            gfx.setTransform(v.buttons[i], mat4f::translation(float3{ bx, by, frontZ + 0.002f }) *
                                               mat4f::scaling(float3{ rr * 2.0f, rr * 2.0f, 1.0f }));
            v.glyphs[i].setOpacity(clamp01(v.glyphAlpha.value));
            gfx.setTransform(v.glyphs[i].entity, v.glyphs[i].transformAt(float3{ bx, by, frontZ + 0.004f }, k));
        }

        // title
        if (w) {
            TextStyle ts;
            ts.size = 13.0f;
            ts.weight = 600;
            float4 c = wm.focused() == id ? mTheme.textPrimary : mTheme.textSecondary;
            ts.color = { c.x, c.y, c.z, c.w };
            ts.monospacedDigits = false;
            v.title.setText(gfx, w->title, ts, screen.dpr);
        }
        gfx.setTransform(v.title.entity, v.title.transformAt(float3{ 0, by, frontZ + 0.003f }, k));
    }
    for (WindowId id : dead) {
        destroyView(gfx, mViews[id]);
        mViews.erase(id);
    }
}

WindowLayer::Hit WindowLayer::hitTest(float x, float y, WindowManager const& wm) const {
    auto const& stack = wm.stack();
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        auto vi = mViews.find(*it);
        if (vi == mViews.end()) continue;
        View const& v = vi->second;
        if (v.phase == Phase::Minimized || v.phase == Phase::Minimizing || v.phase == Phase::Closing) continue;
        Rect r = visualRect(v);
        const float grab = 6.0f, inner = 4.0f;
        if (x < r.x - grab || x > r.x + r.w + grab || y < r.y - grab || y > r.y + r.h + grab) continue;
        Hit h;
        h.id = v.id;
        int edges = 0;
        if (x < r.x + inner) edges |= Left;
        if (x > r.x + r.w - inner) edges |= Right;
        if (y < r.y + inner) edges |= Top;
        if (y > r.y + r.h - inner) edges |= Bottom;
        if (edges) {
            h.part = Part::Edge;
            h.edges = edges;
            return h;
        }
        if (y < r.y + kTitleH) {
            Part parts[3] = { Part::Close, Part::Minimize, Part::Zoom };
            for (int i = 0; i < 3; ++i) {
                float bx = r.x + kButtonX0 + float(i) * kButtonStep, by = r.y + kTitleH * 0.5f;
                if ((x - bx) * (x - bx) + (y - by) * (y - by) < 9.0f * 9.0f) {
                    h.part = parts[i];
                    return h;
                }
            }
            h.part = Part::Title;
            return h;
        }
        h.part = Part::Content;
        return h;
    }
    return {};
}

void WindowLayer::destroy(Gfx& gfx) {
    for (auto& [id, v] : mViews) destroyView(gfx, v);
    mViews.clear();
}

} // namespace fd
