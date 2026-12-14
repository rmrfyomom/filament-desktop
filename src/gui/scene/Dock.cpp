#include "scene/Dock.h"

#include <filament/RenderableManager.h>
#include <math/mat3.h>

#include <algorithm>
#include <cmath>

using namespace filament;
using filament::math::mat3f;

namespace fd {
namespace {

constexpr float kBase = 58.0f;          // cube size at rest (points)
constexpr float kGap = 20.0f;
constexpr float kPad = 24.0f;
constexpr float kSeparator = 18.0f;     // extra space before the last item (trash)
constexpr float kMagnify = 0.55f;
constexpr float kShelfH = 20.0f;        // shelf thickness on screen (points)
constexpr float kShelfDepth = 1.1f;     // world units front-to-back
constexpr float kShelfBottom = 12.0f;
constexpr bool kShowShelf = false;
constexpr float kLiquidBend = 1.4f;   // liquid edge stretch of the active (corner) cube
constexpr float kLiquidRim = 2.5f;
constexpr float kDockZ = 3.0f;
constexpr float kCornerSize = 96.0f;
constexpr float kCornerZ = 3.4f;
constexpr float kFlightTime = 0.8f;
constexpr float kIconScale = 0.8f;     // icon billboard size relative to the cube

mat4f billboard(float3 worldPos, float3 cam) {
    float3 z = normalize(cam - worldPos);
    float3 x = normalize(cross(float3{ 0, 1, 0 }, z));
    float3 y = cross(z, x);
    return mat4f(mat3f(x, y, z));
}

float shelfCenterY(Screen const& s) { return s.hPt - kShelfBottom - kShelfH * 0.5f; }
float shelfTopY(Screen const& s) { return s.hPt - kShelfBottom - kShelfH; }

void setShadow(MaterialInstance* mi, float2 quadHalf, float2 rectHalf, float radius, float blur, float opacity,
               float3 color) {
    mi->setParameter("quadHalf", quadHalf);
    mi->setParameter("rectHalf", rectHalf);
    mi->setParameter("radius", radius);
    mi->setParameter("blur", blur);
    mi->setParameter("opacity", opacity);
    mi->setParameter("color", color);
}

} // namespace

void Dock::create(Gfx& gfx, Theme const& theme, std::vector<AppInfo> const& apps, Screen const& screen) {
    mTheme = theme;
    mScreen = screen;

    // Shelf
    // Opaque, pearly shelf: it has to be in the opaque pass so the refractive cubes standing
    // on it can see (and bend) it.
    miShelf = gfx.instance(Mat::LitColor);
    miShelf->setParameter("roughness", 0.22f);
    miShelf->setParameter("metallic", 0.0f);
    miShelf->setParameter("clearCoat", 1.0f);
    mShelfBox.create(gfx.engine(), float3{ 4.0f, kShelfH * kUnitsPerPt * 0.5f, kShelfDepth * 0.5f },
                     float3{ 0.1f, 0.0999f, 0.0999f }, 6, false);
    mShelf = gfx.createRenderable(mShelfBox.mesh(), miShelf);

    miShelfShadow = gfx.instance(Mat::SoftShadow);
    mShelfShadow = gfx.createRenderable(gfx.quad, miShelfShadow, { .priority = 3 });
    // The shelf is hidden: the cubes just hang above the bottom edge. Kept (and still laid
    // out every frame) so it can come back with one flag.
    if (!kShowShelf) {
        gfx.setVisible(mShelf, false);
        gfx.setVisible(mShelfShadow, false);
    }
    miCornerShadow = gfx.instance(Mat::SoftShadow);
    mCornerShadow = gfx.createRenderable(gfx.quad, miCornerShadow, { .priority = 3 });

    float phase = 0.0f;
    for (auto const& app : apps) {
        Item it;
        it.app = app;
        it.phase = phase;
        phase += 1.3f;
        it.root = gfx.createGroup();

        it.icon = gfx.createTexture(gfx.raster().appIcon(app, 256), true);
        // The icon is an alpha-tested billboard in the opaque pass; the glass refracts it.
        it.miSprite = gfx.instance(Mat::Icon);
        it.miSprite->setParameter("image", it.icon, gfx.sampler(true));
        it.miSprite->setParameter("brightness", 1.0f);
        it.sprite = gfx.createRenderable(gfx.quad, it.miSprite, { .culling = false }, it.root);

        it.miGlass = gfx.instance(Mat::GlassCube);
        it.miGlass->setParameter("thickness", 0.5f);
        it.miGlass->setParameter("highlight", 0.0f);
        it.miGlass->setParameter("lightDir", normalize(float3{ -0.45f, 0.8f, 0.4f }));
        it.miGlass->setParameter("edgeBend", 0.0f);       // liquid stretch: only for the active
        it.miGlass->setParameter("rimThickness", 0.0f);   // app's cube in the corner (see update)
        it.glass = gfx.createRenderable(gfx.glassCube, it.miGlass, {}, it.root);
        if (!mDepthMi) mDepthMi = gfx.instance(Mat::DepthOnly);
        gfx.createRenderable(gfx.glassCube, mDepthMi, { .overlay = true }, it.glass);   // follows the cube
        // No direct sunlight on the glass: on a perfectly smooth face the sun's highlight is
        // a near-infinite point that blooms into a white blob when a cube leans into it. The
        // glass still reflects the whole environment (and its rim light) instead.
        {
            auto ri = gfx.rm().getInstance(it.glass);
            gfx.rm().setLightChannel(ri, 0, false);
            gfx.rm().setLightChannel(ri, 1, true);
        }

        it.miDot = gfx.instance(Mat::LitColor);
        it.miDot->setParameter("roughness", 0.2f);
        it.miDot->setParameter("metallic", 0.0f);
        it.miDot->setParameter("clearCoat", 1.0f);
        it.miDot->setParameter("emissive", float3(0.0f));
        it.dot = gfx.createRenderable(gfx.sphere, it.miDot);
        mItems.push_back(it);
    }
    setTheme(theme);

    mTooltip.create(gfx, {}, 7);
    mTooltip.setOpacity(0.0f);
    mTooltipOccluder = gfx.createRenderable(gfx.quad, mDepthMi, { .culling = false, .overlay = true }, mTooltip.entity);
    gfx.setVisible(mTooltipOccluder, false);
    layout(0.0f);
    for (auto& it : mItems) {
        it.cur = slotCenter(it);
        it.curSize = it.sizePt;
    }
    mShelfWidth.snap(mShelfRight - mShelfLeft);
}

void Dock::setPointer(float x, float y) {
    mPointerX = x;
    mPointerY = y;
    mPointerKnown = true;
    float top = shelfTopY(mScreen) - kBase * 1.7f - 16.0f;
    mPointerInside = y >= top && y <= mScreen.hPt && x >= mShelfLeft - 10.0f && x <= mShelfRight + 10.0f;
}

void Dock::layout(float dt) {
    size_t n = mItems.size();
    // rest positions decide magnification so the dock doesn't "chase" the pointer
    float total0 = float(n) * (kBase + kGap) + 2.0f * kPad + kSeparator;
    // Leave room for the spinning cube, even at a large UI scale.
    float available = std::max(1.f, mScreen.wPt - 144.f);
    float fit = std::min(1.f, available / total0);
    float start0 = std::max(144.f, (mScreen.wPt - total0 * fit) * 0.5f);
    mHover = -1;
    for (size_t i = 0; i < n; ++i) {
        float x0 = start0 + fit * (kPad + (float(i) + 0.5f) * (kBase + kGap) + (i + 1 == n ? kSeparator : 0.0f));
        float m = 1.0f;
        if (mPointerInside) {
            float d = (mPointerX - x0) / ((kBase + kGap) * fit);
            m = 1.0f + kMagnify * std::exp(-d * d / (2.0f * 1.05f * 1.05f));
        }
        mItems[i].mag.target = m;
        mItems[i].mag.update(dt);
    }
    float total = 2.0f * kPad + kSeparator;
    for (auto& it : mItems) total += kBase * it.mag.value + kGap;
    fit = std::min(1.f, available / total);
    mShelfLeft = std::max(144.f, (mScreen.wPt - total * fit) * 0.5f);
    mShelfRight = mShelfLeft + total * fit;
    float x = mShelfLeft + kPad * fit;
    for (size_t i = 0; i < n; ++i) {
        auto& it = mItems[i];
        if (i + 1 == n) x += kSeparator * fit;
        float w = (kBase * it.mag.value + kGap) * fit;
        it.slotWidth = w;
        it.slotX = x + w * 0.5f;
        it.sizePt = kBase * it.mag.value * fit;
        x += w;
    }
    mTopY = shelfTopY(mScreen) - kBase - 12.0f;

    if (mPointerInside) {
        float best = 1e9f;
        for (size_t i = 0; i < n; ++i) {
            auto const& it = mItems[i];
            if (it.place != Place::Dock) continue;
            float3 c = slotCenter(it);
            float dx = mPointerX - c.x, dy = mPointerY - c.y;
            if (std::abs(dx) < it.slotWidth * 0.5f && dy > -it.sizePt * 0.7f && dy < it.sizePt) {
                if (std::abs(dx) < best) { best = std::abs(dx); mHover = int(i); }
            }
        }
    }
}

float3 Dock::slotCenter(Item const& it) const {
    float y = shelfTopY(mScreen) - it.sizePt * 0.5f - 3.0f - it.lift.value;
    return { it.slotX, y, kDockZ };
}

float3 Dock::cornerCenter() const {
    return { 26.0f + kCornerSize * 0.5f, mScreen.hPt - 30.0f - kCornerSize * 0.5f, kCornerZ };
}

void Dock::setTheme(Theme const& theme) {
    mTheme = theme;
    miShelf->setParameter("baseColor", theme.shelfColor);
    miShelf->setParameter("emissive", theme.shelfColor * 0.12f);
    for (auto& it : mItems) {
        it.miGlass->setParameter("tint", theme.glassTint);
        it.miGlass->setParameter("ior", theme.glassIor);
        it.miGlass->setParameter("glowColor", theme.glassGlow);
        it.miGlass->setParameter("rimColor", theme.glassRim);
        it.miGlass->setParameter("clarity", theme.glassClarity);
        it.miGlass->setParameter("milk", theme.glassMilk);
        it.miDot->setParameter("baseColor", theme.runningDot);
    }
    mTooltipStale = true;   // re-render the tooltip in the new colours next time it shows
}

void Dock::update(Gfx& gfx, float t, float dt, Screen const& screen, State const& state) {
    mScreen = screen;
    layout(dt);
    float k = kUnitsPerPt;
    float3 cam = screen.cameraPos();

    // ---- shelf
    mShelfWidth.target = mShelfRight - mShelfLeft;
    mShelfWidth.update(dt);
    float shelfW = mShelfWidth.value;
    mShelfBox.resize(gfx.engine(), float3{ shelfW * k * 0.5f, kShelfH * k * 0.5f, kShelfDepth * 0.5f });
    {
        float z = kDockZ;
        float3 p = screen.toWorld((mShelfLeft + mShelfRight) * 0.5f, shelfCenterY(screen), z);
        gfx.setTransform(mShelf, mat4f::translation(p) * mat4f::scaling(float3(screen.scaleAt(z))));
        float zs = kDockZ - kShelfDepth * 0.5f - 0.05f;
        float3 ps = screen.toWorld((mShelfLeft + mShelfRight) * 0.5f, shelfCenterY(screen) + 4.0f, zs);
        float s = screen.scaleAt(zs);
        float2 rect{ shelfW * k * 0.5f, kShelfH * k * 0.5f + 0.1f };
        float2 quad = rect + float2(0.45f);
        setShadow(miShelfShadow, quad, rect, 0.12f, 0.4f, mTheme.shadowOpacity * 0.8f, mTheme.shadowColor);
        gfx.setTransform(mShelfShadow, mat4f::translation(ps) * mat4f::scaling(float3{ quad.x * 2 * s, quad.y * 2 * s, 1 }));
    }

    // ---- cubes
    bool cornerOccupied = false;
    for (size_t i = 0; i < mItems.size(); ++i) {
        auto& it = mItems[i];
        bool wantCorner = !state.focusedApp.empty() && it.app.id == state.focusedApp;
        bool hovered = int(i) == mHover;
        bool running = state.running.count(it.app.id) > 0;

        if (wantCorner && (it.place == Place::Dock || it.place == Place::ToDock)) {
            it.place = Place::ToCorner;
            it.flightT = 0.0f;
            it.flightFrom = it.cur;
            it.flightFromSize = it.curSize;
            it.spinVel += 10.0f;
        } else if (!wantCorner && (it.place == Place::Corner || it.place == Place::ToCorner)) {
            it.place = Place::ToDock;
            it.flightT = 0.0f;
            it.flightFrom = it.cur;
            it.flightFromSize = it.curSize;
            it.spinVel -= 6.0f;
        }

        it.lift.target = hovered ? 8.0f : 0.0f;
        it.lift.update(dt);
        it.hoverRot.target = hovered ? 0.55f : 0.0f;
        it.hoverRot.update(dt);
        it.dotScale.target = running && it.place != Place::Corner ? 1.0f : (running ? 0.6f : 0.0f);
        it.dotScale.update(dt);

        float tilt = 0.0f;
        switch (it.place) {
            case Place::Dock: {
                it.cur = slotCenter(it);
                it.curSize = it.sizePt;
                // come to rest facing forward
                // settle on half turns: the squircle front (or the identical back) faces
                // the screen, never a side wall
                float half = kPi;
                it.spinVel = approach(it.spinVel, 0.0f, 3.0f, dt);
                it.spin += it.spinVel * dt;
                if (std::abs(it.spinVel) < 0.5f)
                    it.spin = approach(it.spin, std::round(it.spin / half) * half, 5.0f, dt);
                it.glow.target = hovered ? 1.0f : 0.0f;
                tilt = 0.05f * std::sin(t * 0.9f + it.phase);
                break;
            }
            case Place::ToCorner:
            case Place::ToDock: {
                bool toCorner = it.place == Place::ToCorner;
                it.flightT += dt / kFlightTime;
                float u = clamp01(it.flightT);
                float3 to = toCorner ? cornerCenter() : slotCenter(it);
                float toSize = toCorner ? kCornerSize : it.sizePt;
                float e = easeInOutCubic(u);
                it.cur = it.flightFrom + (to - it.flightFrom) * e;
                it.cur.y -= std::sin(u * kPi) * (toCorner ? 170.0f : 110.0f);   // the jump
                it.cur.z += std::sin(u * kPi) * 1.2f;
                it.curSize = lerp(it.flightFromSize, toSize, toCorner ? easeOutBack(u, 1.4f) : e);
                it.spin += it.spinVel * dt;
                it.glow.target = toCorner ? 1.0f : 0.0f;
                tilt = std::sin(u * kPi) * 0.6f;
                if (u >= 1.0f) it.place = toCorner ? Place::Corner : Place::Dock;
                break;
            }
            case Place::Corner: {
                it.cur = cornerCenter();
                it.cur.y += std::sin(t * 1.6f) * 4.0f;
                it.curSize = kCornerSize;
                it.spinVel = approach(it.spinVel, 1.2f, 1.6f, dt);
                it.spin += it.spinVel * dt;
                it.glow.target = 0.55f;
                tilt = 0.32f + 0.08f * std::sin(t * 0.8f);
                break;
            }
        }
        if (it.place != Place::Dock) cornerOccupied = cornerOccupied || it.place == Place::Corner || it.flightT > 0.5f;
        it.glow.update(dt);

        float s = screen.scaleAt(it.cur.z);
        float3 wp = screen.toWorld(it.cur.x, it.cur.y, it.cur.z);
        float size = it.curSize * k * s;
        gfx.setTransform(it.root, mat4f::translation(wp) * mat4f::scaling(float3(size)));
        // Cubes lean towards the pointer, so moving the mouse makes the light flow over them.
        float lookX = 0.0f, lookY = 0.0f;
        if (mPointerKnown) {
            lookX = std::clamp((mPointerX - it.cur.x) / 700.0f, -1.0f, 1.0f);
            lookY = std::clamp((mPointerY - it.cur.y) / 500.0f, -1.0f, 1.0f);
        }
        it.lookX = approach(it.lookX, lookX, 5.0f, dt);
        it.lookY = approach(it.lookY, lookY, 5.0f, dt);
        mat4f rot = mat4f::rotation(tilt + it.lookY * 0.45f, float3{ 1, 0, 0 }) *
                    mat4f::rotation(it.spin + it.hoverRot.value + it.lookX * 0.6f +
                                        0.12f * std::sin(t * 0.6f + it.phase),
                                    float3{ 0, 1, 0 });
        gfx.setTransform(it.glass, rot);
        gfx.setTransform(it.sprite, billboard(wp, cam) * mat4f::scaling(float3{ kIconScale, kIconScale, 1.0f }));
        it.miGlass->setParameter("highlight", it.glow.value);
        it.miGlass->setParameter("thickness", size * 0.12f);
        // Liquid stretch is off in the dock and fades in as the cube flies to the corner
        // (and back out when it returns).
        bool active = it.place == Place::ToCorner || it.place == Place::Corner;
        it.liquid = approach(it.liquid, active ? 1.0f : 0.0f, 3.0f, dt);
        it.miGlass->setParameter("edgeBend", kLiquidBend * it.liquid);
        it.miGlass->setParameter("rimThickness", kLiquidRim * it.liquid);

        // running indicator on the shelf's front edge
        float dz = kDockZ + kShelfDepth * 0.5f + 0.01f;
        float ds = screen.scaleAt(dz);
        float3 dp = screen.toWorld(it.slotX, shelfCenterY(screen), dz);
        float r = 2.8f * k * ds * it.dotScale.value;
        gfx.setTransform(it.dot, mat4f::translation(dp) * mat4f::scaling(float3{ r, r, r * 0.5f + 1e-4f }));
    }

    // ---- corner pedestal shadow
    {
        float3 c = cornerCenter();
        float zs = c.z - 1.2f;
        float s = screen.scaleAt(zs);
        float3 p = screen.toWorld(c.x, c.y + kCornerSize * 0.62f, zs);
        float2 rect{ kCornerSize * k * 0.28f, kCornerSize * k * 0.05f };
        float2 quad = rect + float2(0.4f);
        mCornerShadowAlpha = approach(mCornerShadowAlpha, cornerOccupied ? 1.0f : 0.0f, 6.0f, dt);
        setShadow(miCornerShadow, quad, rect, rect.y, 0.45f, mTheme.shadowOpacity * 0.9f * mCornerShadowAlpha,
                  mTheme.shadowColor);
        gfx.setTransform(mCornerShadow, mat4f::translation(p) * mat4f::scaling(float3{ quad.x * 2 * s, quad.y * 2 * s, 1 }));
    }

    // ---- tooltip
    if (mHover >= 0) {
        if (mHover != mTooltipItem || mTooltipStale) {
            mTooltipStale = false;
            TextStyle st;
            st.size = 13.0f;
            st.weight = 500;
            st.color = { mTheme.textPrimary.x, mTheme.textPrimary.y, mTheme.textPrimary.z, 1.0f };
            st.background = { mTheme.tooltipBg.x, mTheme.tooltipBg.y, mTheme.tooltipBg.z, mTheme.tooltipBg.w };
            st.padX = 10.0f;
            st.padY = 4.0f;
            mTooltip.setText(gfx, mItems[size_t(mHover)].app.name, st, screen.dpr);
            mTooltipItem = mHover;
        }
        mTooltipAlpha.target = 1.0f;
    } else {
        mTooltipAlpha.target = 0.0f;
    }
    mTooltipAlpha.update(dt);
    if (mTooltipItem >= 0) {
        auto const& it = mItems[size_t(mTooltipItem)];
        float z = kDockZ + 0.6f;
        float s = screen.scaleAt(z);
        float y = it.cur.y - it.curSize * 0.5f - 26.0f + (1.0f - mTooltipAlpha.value) * 8.0f;
        gfx.setTransform(mTooltip.entity, mTooltip.transformAt(screen.toWorld(it.cur.x, y, z), k * s));
        mTooltip.setOpacity(clamp01(mTooltipAlpha.value));
    }
    bool showOcc = mTooltipItem >= 0 && mTooltipAlpha.value > 0.05f;
    if (showOcc != mTooltipOccluderShown) {
        gfx.setVisible(mTooltipOccluder, showOcc);
        mTooltipOccluderShown = showOcc;
    }
}

Dock::Hit Dock::hitTest(float x, float y) const {
    Hit h;
    for (size_t i = 0; i < mItems.size(); ++i) {
        auto const& it = mItems[i];
        if (it.place == Place::Dock) continue;
        float dx = x - it.cur.x, dy = y - it.cur.y;
        if (dx * dx + dy * dy < it.curSize * it.curSize * 0.36f) {
            h.item = int(i);
            h.corner = true;
            return h;
        }
    }
    for (size_t i = 0; i < mItems.size(); ++i) {
        auto const& it = mItems[i];
        if (it.place != Place::Dock) continue;
        float3 c = slotCenter(it);
        if (std::abs(x - c.x) < it.slotWidth * 0.5f && y > c.y - it.sizePt * 0.6f &&
            y < shelfTopY(mScreen) + kShelfH) {
            h.item = int(i);
            return h;
        }
    }
    // an empty slot (its cube is in the corner) still belongs to its app
    for (size_t i = 0; i < mItems.size(); ++i) {
        auto const& it = mItems[i];
        if (std::abs(x - it.slotX) < it.slotWidth * 0.5f && y > shelfTopY(mScreen) - it.sizePt &&
            y < mScreen.hPt) {
            h.item = int(i);
            return h;
        }
    }
    if (x >= mShelfLeft && x <= mShelfRight && y >= shelfTopY(mScreen) - 6.0f) h.tray = true;
    return h;
}

void Dock::bounce(int item) {
    if (item < 0 || item >= int(mItems.size())) return;
    mItems[size_t(item)].lift.kick(520.0f);
    mItems[size_t(item)].spinVel += 7.0f;
}

int Dock::indexOf(std::string const& appId) const {
    for (size_t i = 0; i < mItems.size(); ++i)
        if (mItems[i].app.id == appId) return int(i);
    return -1;
}

float2 Dock::anchorOf(std::string const& appId) const {
    int i = indexOf(appId);
    if (i < 0) return { mScreen.wPt * 0.5f, mScreen.hPt };
    auto const& it = mItems[size_t(i)];
    return { it.cur.x, it.cur.y };
}

void Dock::destroy(Gfx& gfx) {
    for (auto& it : mItems) {
        gfx.destroyEntity(it.root);
        gfx.destroyEntity(it.dot);
        gfx.engine().destroy(it.icon);
    }
    mItems.clear();
    mTooltip.destroy(gfx);
    gfx.destroyEntity(mShelf);
    gfx.destroyEntity(mShelfShadow);
    gfx.destroyEntity(mCornerShadow);
    mShelfBox.destroy(gfx.engine());
}

} // namespace fd
