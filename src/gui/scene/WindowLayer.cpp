#include "scene/WindowLayer.h"

#include "shell/ClientBackend.h"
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
constexpr float kButtonR = 9.0f;
constexpr float kButtonX0 = 18.0f;
constexpr float kButtonStep = 25.0f;
constexpr float kOpenTime = 0.5f;
constexpr float kCloseTime = 0.38f;
constexpr float kSourceZ = 3.0f;
constexpr float kContentLift = 0.001f;
constexpr float kFullscreenZ = 5.0f;     // in front of the dock and menu bar (both at 3)   // content quad, just in front of the slab's face (local)

const char* kButtonGlyphs[3] = { "xmark", "arrow.up.left.and.arrow.down.right", "minus" };

} // namespace

void WindowLayer::setTheme(Theme const& theme) {
    mTheme = theme;
    for (auto& [id, v] : mViews) {
        v.miSlab->setParameter("bodyColor", theme.windowBody);
        v.miSlab->setParameter("titleColor", theme.windowTitle);
        v.miSlab->setParameter("edgeColor", theme.windowEdge);
    }
}

void WindowLayer::create(Gfx& gfx, Theme const& theme, ClientBackend* backend, Settings const& settings) {
    mSettings = &settings;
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
    // overlay view: the slab again, depth only, so it hides other windows' content behind it ...
    v.miDepth = gfx.instance(Mat::DepthOnly);
    v.occluder = gfx.createRenderable(v.box.mesh(), v.miDepth, { .overlay = true }, v.root);
    // ... and the content itself, shown once the client has drawn something
    v.miContent = gfx.instance(Mat::Content);
    v.miContent->setParameter("image", gfx.whiteTexture(), gfx.sampler(false));
    v.miContent->setParameter("gain", 1.0f);
    v.miContent->setParameter("opacity", 1.0f);
    v.content = gfx.createRenderable(gfx.quad, v.miContent, { .culling = false, .overlay = true }, v.root);
    gfx.setVisible(v.content, false);
    v.miStrip = gfx.instance(Mat::Content);
    v.miStrip->setParameter("image", gfx.whiteTexture(), gfx.sampler(false));
    v.miStrip->setParameter("gain", 1.0f);
    v.miStrip->setParameter("opacity", 1.0f);
    v.miStrip->setParameter("radiusPx", 0.0f);
    v.strip = gfx.createRenderable(gfx.quad, v.miStrip, { .priority = 6, .culling = false, .overlay = true }, v.root);
    gfx.setVisible(v.strip, false);

    v.miShadow = gfx.instance(Mat::SoftShadow);
    v.shadow = gfx.createRenderable(gfx.quad, v.miShadow, { .priority = 3 }, v.root);
    // The drop shadow looked painted on; windows float without one (kept for themes that want it).
    if (!kWindowShadow) gfx.setVisible(v.shadow, false);

    for (int i = 0; i < 3; ++i) {
        // Subtle hover background behind each monochrome control.
        v.miBtn[i] = gfx.instance(Mat::Sprite);
        v.miBtn[i]->setParameter("image", gfx.circleTexture(), gfx.sampler(true));
        v.miBtn[i]->setParameter("exposureComp", 1.0f);
        v.buttons[i] = gfx.createRenderable(gfx.quad, v.miBtn[i], {}, v.root);
        v.glyphs[i].create(gfx, v.root, 5, true);

        v.glyphs[i].setOpacity(0.0f);
    }
    v.title.create(gfx, v.root, 4, true);

    if (w.clientDecorated) v.chrome.snap(0);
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
    // then the material instances: Filament keeps committing live ones, and a texture they
    // still name (the client's, freed later by the backend) must not outlive them
    auto& engine = gfx.engine();
    for (filament::MaterialInstance* mi : { v.miSlab, v.miContent, v.miStrip, v.miShadow, v.miDepth, v.miBtn[0], v.miBtn[1], v.miBtn[2] })
        gfx.release(mi);
    if (v.panel) engine.destroy(v.panel);
    if (v.stripTex) engine.destroy(v.stripTex);
}

float WindowLayer::slotOffset(View const& v) const {
    // the desktops lie side by side, 80 points apart; a window being dragged, or carried to
    // the desktop being switched to, stays where it is on screen
    if (v.id == mInteractive || v.pinned) return 0.0f;
    return (float(v.workspace) - mScroll.value) * (mScreen.wPt + 80.0f);
}

Rect WindowLayer::visualRect(View const& v) const {
    float off = slotOffset(v);
    // whole device pixels, so a settled window's content lands exactly on the pixel grid
    float d = std::max(mScreen.dpr, 1.0f);
    auto snap = [d](float x) { return std::round(x * d) / d; };
    return { snap(v.x.value + off), snap(v.y.value), snap(v.w.value), snap(v.h.value) };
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
        // moved to the desktop being switched to while on screen: carried along
        if (w->workspace != v.workspace && w->workspace == wm.workspace() && v.visible &&
            std::abs(float(v.workspace) - mScroll.value) < 0.5f)
            v.pinned = true;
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
            v.anchor = { visualRect(v).cx(), screen.hPt + v.h.value * 0.15f };
            if (!v.visible) { v.p = 0.0f; }
        }
    }

    mScroll.target = float(wm.workspace());
    mScroll.update(dt);
    for (auto& [id, v] : mViews)
        if (v.pinned && std::abs(mScroll.value - float(v.workspace)) < 0.01f) v.pinned = false;
    mRevealSpring.target = mReveal ? 1.0f : 0.0f;
    mRevealSpring.update(dt);
    mRevealAmount = clamp01(mRevealSpring.value);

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
            // a dragged window is lifted towards the viewer (same footprint: it is scaled for
            // its depth), so its tilt can't swing a corner into the windows behind it
            if (id == mInteractive) v.z.target += 2.5f;
            // fullscreen: in front of the dock and the menu bar, undecorated
            if (w->fullscreen) v.z.target = kFullscreenZ;
            v.chrome.target = w->fullscreen || w->clientDecorated ? 0.0f : 1.0f;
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
        v.chrome.update(dt);
        float chrome = clamp01(v.chrome.value);
        float th = kTitleH * chrome;   // title bar height, shrinking away into fullscreen

        Rect vr = visualRect(v);
        float wW = std::max(vr.w, 60.0f), wH = std::max(vr.h, 60.0f);
        v.box.resize(gfx.engine(), float2{ wW * k * 0.5f, wH * k * 0.5f });

        // presence easing: a swoop out of (or back into) the app's cube
        bool growing = v.phase == Phase::Opening || v.phase == Phase::Restoring || v.phase == Phase::Live;
        float e = growing ? easeOutBack(v.p, 0.9f) : easeInOutCubic(v.p);
        float ep = clamp01(e);
        Rect r = visualRect(v);
        float cx = lerp(v.anchor.x, r.cx(), ep);
        float cy = lerp(v.anchor.y, r.cy(), ep);
        float z = lerp(kSourceZ, v.z.value, ep);
        float scale = lerp(v.phase == Phase::Closing ? 0.22f : 0.05f, 1.0f, e);
        float swoop = v.phase == Phase::Closing ? 0.0f : (1.0f - ep);
        // Scale and place the slab so that its *content plane* (the front face), not its
        // middle, maps one point to one point: then a settled window shows the client's
        // pixels 1:1 whatever its depth in the stack.
        float front = kThick * 0.5f + kContentLift;
        float s = (screen.distance - z) / (screen.distance + front);
        float3 at = screen.toWorld(cx, cy, z + s * front);
        at.z = z;

        mat4f rot = mat4f::rotation(v.tiltX.value + swoop * 0.5f, float3{ 1, 0, 0 }) *
                    mat4f::rotation(v.tiltY.value - swoop * 0.6f * (v.anchor.x < r.cx() ? 1.0f : -1.0f),
                                    float3{ 0, 1, 0 });
        gfx.setTransform(v.root, mat4f::translation(at) * rot * mat4f::scaling(float3(s * std::max(scale, 0.001f))));

        // slab material
        float f = clamp01(v.focus.value);
        v.miSlab->setParameter("size", float2{ wW * k, wH * k });
        v.miSlab->setParameter("focus", f);
        v.miSlab->setParameter("titleHeight", th * k);
        if (mBackend) {
            if (w && id == mSettings->window) {
                float h = w->rect.h - (w->fullscreen ? 0 : kTitleH);
                if (v.revision != mSettings->revision || v.panelW != w->rect.w || v.panelH != h || v.panelDpr != screen.dpr) {
                    v.panelW = w->rect.w;
                    v.panelH = h;
                    v.panelDpr = screen.dpr;
                    v.revision = mSettings->revision;
                    auto pixels = mSettings->draw(gfx.raster(), v.panelW, h, screen.dpr, mTheme.kind == Theme::Kind::Dark);
                    gfx.updateTexture(v.panel, pixels, false);
                    v.boundTex = nullptr;
                }
            }
            Texture* tex = v.panel ? v.panel : mBackend->contentTexture(id);
            if (tex && tex != v.boundTex) {
                // an sRGB texture decodes when sampled; a plain RGBA one (a buffer shared with the
                // compositor on the GPU) holds the sRGB bytes as they are
                float raw = tex->getFormat() == Texture::InternalFormat::RGBA8 ? 1.0f : 0.0f;
                // the slab keeps a lit copy for the main view (what the glass cubes refract)
                v.miSlab->setParameter("content", tex, gfx.sampler(false));
                v.miSlab->setParameter("hasContent", 1.0f);
                v.miSlab->setParameter("contentRaw", raw);
                v.miContent->setParameter("image", tex, gfx.sampler(false));
                v.miContent->setParameter("raw", raw);
                if (!v.boundTex) gfx.setVisible(v.content, true);
                v.boundTex = tex;
            }
        }
        {   // the content quad covers the content area, below the title bar
            float ch = std::max(wH - th, 1.0f);
            gfx.setTransform(v.content, mat4f::translation(float3{ 0, -th * k * 0.5f, front }) *
                                            mat4f::scaling(float3{ wW * k, ch * k, 1.0f }));
            v.miContent->setParameter("sizePx", float2{ wW, ch } * screen.dpr);
            v.miContent->setParameter("radiusPx", kRadius / k * screen.dpr * (w && w->clientDecorated && !w->fullscreen ? 1.0f : chrome));
        }
        bool fullscreen = w && w->fullscreen;
        if (fullscreen != v.direct) {
            // fullscreen content (and its strip) also belong to the direct-mode layer
            uint8_t bits = fullscreen ? kDirectLayer : 0;
            for (Entity e : { v.content, v.strip })
                gfx.rm().setLayerMask(gfx.rm().getInstance(e), kDirectLayer, bits);
            v.direct = fullscreen;
        }
        {   // fullscreen: the title strip slides down from the top edge when asked for
            float reveal = fullscreen ? mRevealAmount : 0.0f;
            bool show = reveal > 0.001f;
            if (show) {
                int pw = int(std::lround(wW * screen.dpr));
                bool dark = mTheme.kind == Theme::Kind::Dark;
                std::string title = w ? w->title : v.stripTitle;
                if (!v.stripTex || pw != v.stripW || dark != v.stripDark || title != v.stripTitle) {
                    Bitmap b = gfx.raster().titleStrip(title, pw, int(std::lround(kTitleH * screen.dpr)), screen.dpr, dark);
                    if (v.stripTex) gfx.engine().destroy(v.stripTex);   // not drawn yet this frame
                    v.stripTex = gfx.createTexture(b, false);
                    v.miStrip->setParameter("image", v.stripTex, gfx.sampler(false));
                    v.stripW = pw;
                    v.stripDark = dark;
                    v.stripTitle = title;
                }
                float sy = wH * k * 0.5f - kTitleH * k * 0.5f + (1.0f - reveal) * kTitleH * k;
                gfx.setTransform(v.strip, mat4f::translation(float3{ 0, sy, front }) *
                                              mat4f::scaling(float3{ wW * k, kTitleH * k, 1.0f }));
                v.miStrip->setParameter("sizePx", float2{ wW, kTitleH } * screen.dpr);
            }
            if (show != v.stripShown) {
                gfx.setVisible(v.strip, show);
                v.stripShown = show;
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

        // Right-aligned window controls
        float frontZ = kThick * 0.5f;
        float by = wH * k * 0.5f - kTitleH * k * 0.5f;
        bool hoverGroup = mHover.id == id &&
                          (mHover.part == Part::Close || mHover.part == Part::Minimize || mHover.part == Part::Zoom);
        v.glyphAlpha.target = hoverGroup ? 1.0f : 0.0f;
        v.glyphAlpha.update(dt);
        for (int i = 0; i < 3; ++i) {
            v.miBtn[i]->setParameter("color", float4(mTheme.windowEdge, 1.0f) *
                (0.3f * clamp01(v.glyphAlpha.value) * chrome));
            float bx = wW * k * 0.5f - (kButtonX0 + float(i) * kButtonStep) * k;
            float rr = kButtonR * k;
            gfx.setTransform(v.buttons[i], mat4f::translation(float3{ bx, by, frontZ + 0.002f }) *
                                               mat4f::scaling(float3{ rr * 2.0f, rr * 2.0f, 1.0f }));
            float4 ink = mTheme.textPrimary;
            v.glyphs[i].setSymbol(gfx, kButtonGlyphs[i], 11, 600, { ink.x, ink.y, ink.z, 1 }, screen.dpr);
            v.glyphs[i].setOpacity(chrome * (0.72f + 0.28f * f));
            auto pos = v.glyphs[i].crispCenter(r.cx() + bx / k, r.cy() - by / k, screen.dpr);
            gfx.setTransform(v.glyphs[i].entity, v.glyphs[i].transformAt(
                float3{ (pos.x - r.cx()) * k, (r.cy() - pos.y) * k, front }, k));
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
        v.title.setOpacity(chrome);
        auto center = v.title.crispCenter(r.cx(), r.y + kTitleH * 0.5f, screen.dpr);
        gfx.setTransform(v.title.entity, v.title.transformAt(float3{ (center.x - r.cx()) * k, (r.cy() - center.y) * k, front }, k));

        // nothing of it shows outside its own desktop (a window pushed past the screen's edge
        // must not peek into the next one); 0..1 across the screen
        float slot = slotOffset(v) / screen.wPt;
        float2 clip{ slot, slot + 1.0f };
        for (filament::MaterialInstance* mi : { v.miSlab, v.miContent, v.miStrip, v.miDepth, v.miBtn[0], v.miBtn[1],
                                                v.miBtn[2], v.glyphs[0].mi, v.glyphs[1].mi, v.glyphs[2].mi, v.title.mi })
            mi->setParameter("clipX", clip);
        float left = std::max(slot, (r.x + 12) / screen.wPt);
        float right = std::min(slot + 1, (r.x + r.w - 86) / screen.wPt);
        if (right > left) v.title.mi->setParameter("clipX", float2{ left, right });
        else v.title.setOpacity(0);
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
        if (v.workspace != wm.workspace() && !v.pinned && v.id != mInteractive) continue;
        Rect r = visualRect(v);
        Window const* w = wm.find(v.id);
        if (w && w->fullscreen) {
            // all content, except the title strip while it is revealed
            if (x < r.x || x > r.x + r.w || y < r.y || y > r.y + r.h) continue;
            Hit h;
            h.id = v.id;
            h.part = Part::Content;
            if (revealShown() && y < r.y + kTitleH) {
                h.part = Part::Title;
                Part parts[3] = { Part::Close, Part::Zoom, Part::Minimize };
                for (int i = 0; i < 3; ++i) {
                    float bx = r.x + r.w - kButtonX0 - float(i) * kButtonStep, by = r.y + kTitleH * 0.5f;
                    if ((x - bx) * (x - bx) + (y - by) * (y - by) < 9.0f * 9.0f) h.part = parts[i];
                }
            }
            return h;
        }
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
        if (!w->clientDecorated && y < r.y + kTitleH) {
            Part parts[3] = { Part::Close, Part::Zoom, Part::Minimize };
            for (int i = 0; i < 3; ++i) {
                float bx = r.x + r.w - kButtonX0 - float(i) * kButtonStep, by = r.y + kTitleH * 0.5f;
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

WindowId WindowLayer::directWindow(WindowManager const& wm) const {
    if (std::abs(mScroll.value - mScroll.target) > 1e-3f) return kNoWindow;
    WindowId top = wm.topmostOn(wm.workspace());
    Window const* w = top ? wm.find(top) : nullptr;
    if (!w || !w->fullscreen) return kNoWindow;
    auto it = mViews.find(top);
    if (it == mViews.end()) return kNoWindow;
    View const& v = it->second;
    // settled: fully open, no decorations left, at its final size and depth
    bool settled = v.phase == Phase::Live && v.chrome.value < 0.001f && std::abs(v.z.value - v.z.target) < 0.01f &&
                   std::abs(v.w.value - v.w.target) < 0.25f && std::abs(v.h.value - v.h.target) < 0.25f &&
                   std::abs(v.x.value - v.x.target) < 0.25f && std::abs(v.y.value - v.y.target) < 0.25f;
    return settled && v.boundTex ? top : kNoWindow;
}

void WindowLayer::destroy(Gfx& gfx) {
    for (auto& [id, v] : mViews) destroyView(gfx, v);
    mViews.clear();
}

} // namespace fd
