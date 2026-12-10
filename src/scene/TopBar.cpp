#include "scene/TopBar.h"

#include <cmath>

using namespace filament;

namespace fd {
namespace {

constexpr float kMargin = 8.0f;
constexpr float kBarTop = 7.0f;
constexpr float kBarH = 30.0f;
constexpr float kBarZ = 3.0f;
constexpr float kBarDepth = 0.16f;
constexpr float kFrontZ = kBarZ + kBarDepth * 0.5f;
constexpr float kPillH = 18.0f;
constexpr float kSpacing = 14.0f;
// The bar is just its elements floating over the wallpaper; flip this to bring back the
// frosted glass slab behind them.
constexpr bool kShowSlab = false;

const char* kMenuTitles[] = { "File", "Edit", "View", "Window", "Help" };

RGBA rgba(float4 c) { return { c.x, c.y, c.z, c.w }; }

std::string batterySymbol(int level) {
    if (level > 87) return "battery.100percent";
    if (level > 62) return "battery.75percent";
    if (level > 37) return "battery.50percent";
    if (level > 12) return "battery.25percent";
    return "battery.0percent";
}

} // namespace

void TopBar::create(Gfx& gfx, Theme const& theme, Screen const& screen) {
    mTheme = theme;
    mScreen = screen;
    float k = kUnitsPerPt;

    miBar = gfx.instance(Mat::Frosted);
    miBar->setParameter("tint", theme.frostTint);
    miBar->setParameter("frost", theme.frostRoughness);
    miBar->setParameter("transmission", theme.frostTransmission);
    miBar->setParameter("thickness", 0.04f);
    mBarBox.create(gfx.engine(), float3{ 7.0f, kBarH * k * 0.5f, kBarDepth * 0.5f },
                   float3{ kBarH * k * 0.5f - 1e-4f, kBarH * k * 0.5f - 1e-4f, kBarDepth * 0.5f - 1e-4f }, 7, false);
    mBar = gfx.createRenderable(mBarBox.mesh(), miBar);

    miShadow = gfx.instance(Mat::SoftShadow);
    mBarShadow = gfx.createRenderable(gfx.quad, miShadow, { .priority = 3 });
    if (!kShowSlab) {
        gfx.setVisible(mBar, false);
        gfx.setVisible(mBarShadow, false);
    }

    miHighlight = gfx.instance(Mat::LitColor);
    miHighlight->setParameter("baseColor", float3(0.92f, 0.92f, 0.97f));
    miHighlight->setParameter("roughness", 0.35f);
    miHighlight->setParameter("metallic", 0.0f);
    miHighlight->setParameter("clearCoat", 0.6f);
    miHighlight->setParameter("emissive", float3(0.08f));
    mHighlightBox.create(gfx.engine(), float3{ 0.3f, 0.11f, 0.02f }, float3{ 0.1f, 0.1f, 0.0199f }, 5, false);
    mHighlight = gfx.createRenderable(mHighlightBox.mesh(), miHighlight);

    mLogo.create(gfx);

    for (int i = 0; i < 4; ++i) {
        Pill p;
        p.mi = gfx.instance(Mat::LitColor);
        p.mi->setParameter("roughness", 0.3f);
        p.mi->setParameter("metallic", 0.0f);
        p.mi->setParameter("clearCoat", 1.0f);
        p.mi->setParameter("emissive", float3(0.0f));
        p.box.create(gfx.engine(), float3{ 0.13f, kPillH * k * 0.5f, 0.05f },
                     float3{ kPillH * k * 0.5f - 1e-4f, kPillH * k * 0.5f - 1e-4f, 0.0499f }, 6, false);
        p.entity = gfx.createRenderable(p.box.mesh(), p.mi);
        p.number.create(gfx);
        mPills.push_back(std::move(p));
    }

    mMenus.resize(1 + std::size(kMenuTitles));
    for (size_t i = 0; i < mMenus.size(); ++i) {
        mMenus[i].label.create(gfx);
        mMenus[i].kind = Hit::Menu;
        mMenus[i].index = int(i);
    }
    // status, right to left: clock, control centre, wifi, battery, search
    mStatus.resize(5);
    for (size_t i = 0; i < mStatus.size(); ++i) {
        mStatus[i].label.create(gfx);
        mStatus[i].kind = Hit::Status;
        mStatus[i].index = int(i);
    }
    mStatus[3].extra.create(gfx);
}

void TopBar::placeLabel(Gfx& gfx, Label& l, float cx, float cy, float z, Screen const& s) {
    gfx.setTransform(l.entity, l.transformAt(s.toWorld(cx, cy, z), kUnitsPerPt * s.scaleAt(z)));
}

void TopBar::update(Gfx& gfx, float t, float dt, Screen const& screen, State const& st) {
    mScreen = screen;
    float k = kUnitsPerPt;
    float dpr = screen.dpr;
    float cy = kBarTop + kBarH * 0.5f;
    float labelZ = kFrontZ + 0.012f;
    TextStyle primary;
    primary.size = 13.0f;
    primary.weight = 500;
    primary.color = rgba(mTheme.textPrimary);

    // ---- bar slab
    mWidthPt = screen.wPt - 2.0f * kMargin;
    mBarBox.resize(gfx.engine(), float3{ mWidthPt * k * 0.5f, kBarH * k * 0.5f, kBarDepth * 0.5f });
    gfx.setTransform(mBar, mat4f::translation(screen.toWorld(screen.wPt * 0.5f, cy, kBarZ)) *
                               mat4f::scaling(float3(screen.scaleAt(kBarZ))));
    {
        float zs = kBarZ - kBarDepth * 0.5f - 0.05f;
        float s = screen.scaleAt(zs);
        float2 rect{ mWidthPt * k * 0.5f, kBarH * k * 0.5f };
        float2 quad = rect + float2(0.35f);
        miShadow->setParameter("quadHalf", quad);
        miShadow->setParameter("rectHalf", rect);
        miShadow->setParameter("radius", rect.y);
        miShadow->setParameter("blur", 0.3f);
        miShadow->setParameter("opacity", mTheme.shadowOpacity * 0.55f);
        miShadow->setParameter("color", mTheme.shadowColor);
        gfx.setTransform(mBarShadow, mat4f::translation(screen.toWorld(screen.wPt * 0.5f, cy + 5.0f, zs)) *
                                         mat4f::scaling(float3{ quad.x * 2 * s, quad.y * 2 * s, 1 }));
    }

    // ---- left: logo, workspace pills, menus
    float x = kMargin + 16.0f;
    mLogo.setSymbol(gfx, "sparkles", 14.0f, 600, rgba(float4(mTheme.accent, 1.0f)), dpr);
    placeLabel(gfx, mLogo, x + mLogo.widthPt * 0.5f, cy, labelZ, screen);
    x += mLogo.widthPt + 12.0f;

    for (int i = 0; i < int(mPills.size()); ++i) {
        auto& p = mPills[size_t(i)];
        bool active = i == st.workspace;
        bool occupied = i < int(st.windowsPerWorkspace.size()) && st.windowsPerWorkspace[size_t(i)] > 0;
        p.width.target = active ? 42.0f : 26.0f;
        p.width.update(dt);
        p.active.target = active ? 1.0f : 0.0f;
        p.active.update(dt);
        p.press.update(dt);
        float w = p.width.value;
        p.x = x + w * 0.5f;
        p.box.resize(gfx.engine(), float3{ w * k * 0.5f, kPillH * k * 0.5f, 0.05f });
        float a = clamp01(p.active.value);
        float3 c = mTheme.pillColor * (1.0f - a) + mTheme.pillActiveColor * a;
        p.mi->setParameter("baseColor", c);
        p.mi->setParameter("emissive", mTheme.pillActiveColor * (0.15f * a));
        float z = kFrontZ + 0.012f + 0.03f * a - p.press.value * 0.04f;
        float s = screen.scaleAt(z);
        // only the selected desktop has a pill behind its number; it grows in on switch
        float grow = std::max(a, 1e-3f);
        gfx.setTransform(p.entity, mat4f::translation(screen.toWorld(p.x, cy, z)) * mat4f::scaling(float3(s * grow)));
        TextStyle ns = primary;
        ns.size = 11.0f;
        ns.weight = active ? 700 : (occupied ? 600 : 400);
        ns.color = rgba(active ? mTheme.pillActiveText : (occupied ? mTheme.textPrimary : mTheme.textSecondary));
        p.number.setText(gfx, std::to_string(i + 1), ns, dpr);
        placeLabel(gfx, p.number, p.x, cy, z + 0.055f, screen);
        x += w + 6.0f;
    }
    mPillsEnd = x;
    x += 12.0f;

    for (size_t i = 0; i < mMenus.size(); ++i) {
        auto& m = mMenus[i];
        TextStyle ms = primary;
        if (i == 0) ms.weight = 700;
        m.label.setText(gfx, i == 0 ? st.appName : kMenuTitles[i - 1], ms, dpr);
        m.w = m.label.widthPt;
        m.x = x + m.w * 0.5f;
        placeLabel(gfx, m.label, m.x, cy, labelZ, screen);
        x += m.w + kSpacing * 0.6f;
    }

    // ---- right: status items, right to left
    float rx = screen.wPt - kMargin - 16.0f;
    RGBA ic = rgba(mTheme.textPrimary);
    for (size_t i = 0; i < mStatus.size(); ++i) {
        auto& s = mStatus[i];
        switch (i) {
            case 0: s.label.setText(gfx, st.clock, primary, dpr); break;
            case 1: s.label.setSymbol(gfx, "switch.2", 13.0f, 500, ic, dpr); break;
            case 2: s.label.setSymbol(gfx, "wifi", 13.0f, 500, ic, dpr); break;
            case 3: {
                s.label.setSymbol(gfx, st.charging ? "battery.100percent.bolt" : batterySymbol(st.battery), 15.0f,
                                  400, ic, dpr);
                TextStyle ps = primary;
                ps.size = 12.0f;
                s.extra.setText(gfx, std::to_string(st.battery) + "%", ps, dpr);
                break;
            }
            case 4: s.label.setSymbol(gfx, "magnifyingglass", 13.0f, 500, ic, dpr); break;
        }
        float w = s.label.widthPt + (i == 3 ? s.extra.widthPt + 2.0f : 0.0f);
        s.w = w;
        s.x = rx - w * 0.5f;
        if (i == 3) {
            placeLabel(gfx, s.extra, rx - w + s.extra.widthPt * 0.5f, cy, labelZ, screen);
            placeLabel(gfx, s.label, rx - s.label.widthPt * 0.5f, cy, labelZ, screen);
        } else {
            placeLabel(gfx, s.label, s.x, cy, labelZ, screen);
        }
        rx -= w + kSpacing;
    }

    // ---- hover highlight that glides between items
    Hit h = hitTest(mPointerX, mPointerY);
    Item const* hi = nullptr;
    if (h.kind == Hit::Menu) hi = &mMenus[size_t(h.index)];
    if (h.kind == Hit::Status) hi = &mStatus[size_t(h.index)];
    if (hi) {
        if (mHiA.value < 0.05f) { mHiX.snap(hi->x); mHiW.snap(hi->w + 14.0f); }
        mHiX.target = hi->x;
        mHiW.target = hi->w + 14.0f;
        mHiA.target = 1.0f;
    } else {
        mHiA.target = 0.0f;
    }
    mHiX.update(dt);
    mHiW.update(dt);
    mHiA.update(dt);
    float ha = clamp01(mHiA.value);
    mHighlightBox.resize(gfx.engine(), float3{ std::max(mHiW.value, 24.0f) * k * 0.5f, 0.11f, 0.02f });
    float hz = kFrontZ - 0.012f;
    float hs = screen.scaleAt(hz);
    gfx.setTransform(mHighlight, mat4f::translation(screen.toWorld(mHiX.value, cy, hz)) *
                                     mat4f::scaling(float3{ ha < 0.01f ? 1e-4f : hs, hs * std::max(ha, 0.001f), hs }));
}

void TopBar::press(Hit const& h) {
    if (h.kind == Hit::Workspace && h.index >= 0 && h.index < int(mPills.size()))
        mPills[size_t(h.index)].press.kick(30.0f);
}

TopBar::Hit TopBar::hitTest(float x, float y) const {
    Hit h;
    if (y < kBarTop - 2.0f || y > kBarTop + kBarH + 2.0f || x < kMargin || x > mScreen.wPt - kMargin) return h;
    h.kind = Hit::Bar;
    for (size_t i = 0; i < mPills.size(); ++i) {
        auto const& p = mPills[i];
        if (std::abs(x - p.x) <= p.width.value * 0.5f + 3.0f) return { Hit::Workspace, int(i) };
    }
    for (auto const& m : mMenus)
        if (std::abs(x - m.x) <= m.w * 0.5f + 7.0f) return { Hit::Menu, m.index };
    for (auto const& s : mStatus)
        if (std::abs(x - s.x) <= s.w * 0.5f + 7.0f) return { Hit::Status, s.index };
    return h;
}

float TopBar::bottom() const { return kBarTop + kBarH; }

void TopBar::destroy(Gfx& gfx) {
    gfx.destroyEntity(mBar);
    gfx.destroyEntity(mBarShadow);
    gfx.destroyEntity(mHighlight);
    mLogo.destroy(gfx);
    for (auto& p : mPills) {
        gfx.destroyEntity(p.entity);
        p.box.destroy(gfx.engine());
        p.number.destroy(gfx);
    }
    for (auto& m : mMenus) m.label.destroy(gfx);
    for (auto& s : mStatus) { s.label.destroy(gfx); s.extra.destroy(gfx); }
    mBarBox.destroy(gfx.engine());
    mHighlightBox.destroy(gfx.engine());
}

} // namespace fd
