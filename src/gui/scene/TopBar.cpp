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
    setTheme(theme);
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

    // The top bar is flat: pills and the hover highlight are anti-aliased rounded rectangles
    // drawn on quads (SDF), drawn before the labels on top of them.
    miHighlight = gfx.instance(Mat::SoftShadow);
    mHighlight = gfx.createRenderable(gfx.quad, miHighlight, { .priority = 2 });

    // every text and symbol is crisp: drawn 1:1 in device pixels by the overlay view
    mFps.create(gfx, {}, 4, true);

    for (int i = 0; i < 4; ++i) {
        Pill p;
        p.mi = gfx.instance(Mat::SoftShadow);
        p.entity = gfx.createRenderable(gfx.quad, p.mi, { .priority = 2 });
        p.number.create(gfx, {}, 4, true);
        mPills.push_back(std::move(p));
    }

    mMenus.resize(1 + std::size(kMenuTitles));
    for (size_t i = 0; i < mMenus.size(); ++i) {
        mMenus[i].label.create(gfx, {}, 4, true);
        mMenus[i].kind = Hit::Menu;
        mMenus[i].index = int(i);
    }
    // status, right to left: clock, Bluetooth, Wi-Fi, battery, sound, theme, settings, monitor
    mStatus.resize(Hit::Count);
    for (size_t i = 0; i < mStatus.size(); ++i) {
        mStatus[i].label.create(gfx, {}, 4, true);
        mStatus[i].kind = Hit::Status;
        mStatus[i].index = int(i);
    }
    mStatus[Hit::Battery].extra.create(gfx, {}, 4, true);
}

void TopBar::setTheme(Theme const& theme) {
    mTheme = theme;
    if (miBar) {
        miBar->setParameter("tint", theme.frostTint);
        miBar->setParameter("frost", theme.frostRoughness);
        miBar->setParameter("transmission", theme.frostTransmission);
    }
}

void TopBar::placeLabel(Gfx& gfx, Label& l, float cx, float cy, float z, Screen const& s) {
    float2 c = l.crispCenter(cx, cy, s.dpr);   // texels on device pixels
    gfx.setTransform(l.entity, l.transformAt(s.toWorld(c.x, c.y, z), kUnitsPerPt * s.scaleAt(z)));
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

    // ---- left: workspace pills, menus
    float x = kMargin + 16.0f;
    for (int i = 0; i < int(mPills.size()); ++i) {
        auto& p = mPills[size_t(i)];
        bool active = i == st.workspace;
        bool occupied = i < int(st.windowsPerWorkspace.size()) && st.windowsPerWorkspace[size_t(i)] > 0;
        p.active.set(active ? 1.0f : 0.0f);
        p.active.update(dt);
        p.press.update(dt);
        float w = lerp(26.0f, 42.0f, p.active.value);
        p.x = x + w * 0.5f;
        float a = clamp01(p.active.value);
        float z = kFrontZ + 0.012f;
        // only the selected desktop has a pill behind its number; it fades and grows in
        float press = 1.0f - p.press.value * 0.08f;
        flatRect(gfx, p.entity, p.mi, screen.toWorld(p.x, cy, z), w * (0.6f + 0.4f * a) * press,
                 kPillH * (0.6f + 0.4f * a) * press, k * screen.scaleAt(z), mTheme.pillActiveColor, a);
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
        if (i == Hit::Battery && st.battery < 0) {
            s.w = 0;
            s.label.setOpacity(0);
            s.extra.setOpacity(0);
            continue;
        }
        s.label.setOpacity(1);
        if (i == Hit::Battery) s.extra.setOpacity(1);
        switch (i) {
            case Hit::Monitor: s.label.setSymbol(gfx, "waveform.path.ecg", 14, 500, ic, dpr); break;
            case Hit::Clock: s.label.setText(gfx, st.clock, primary, dpr); break;
            case Hit::Bluetooth:
                s.label.setSymbol(gfx, "bluetooth", 13.0f, 500, ic, dpr);
                if (!s.label.tex) s.label.setText(gfx, "BT", primary, dpr);
                break;
            case Hit::Wifi: s.label.setSymbol(gfx, "wifi", 13.0f, 500, ic, dpr); break;
            case Hit::Battery: {
                s.label.setSymbol(gfx, st.charging ? "battery.100percent.bolt" : batterySymbol(st.battery), 15.0f,
                                  400, ic, dpr);
                TextStyle ps = primary;
                ps.size = 12.0f;
                s.extra.setText(gfx, std::to_string(st.battery) + "%", ps, dpr);
                break;
            }
            case Hit::Audio: s.label.setSymbol(gfx, "speaker.wave.2", 13.0f, 500, ic, dpr); break;
            case Hit::kThemeToggle:   // shows what you'd switch to
                s.label.setSymbol(gfx, mTheme.kind == Theme::Kind::Dark ? "sun.max.fill" : "moon.fill", 13.0f, 500,
                                  ic, dpr);
                break;
            case Hit::kSettings: s.label.setSymbol(gfx, "gearshape", 13.0f, 500, ic, dpr); break;
        }
        float w = s.label.widthPt + (i == Hit::Battery ? s.extra.widthPt + 2.0f : 0.0f);
        s.w = w;
        s.x = rx - w * 0.5f;
        if (i == Hit::Battery) {
            placeLabel(gfx, s.extra, rx - w + s.extra.widthPt * 0.5f, cy, labelZ, screen);
            placeLabel(gfx, s.label, rx - s.label.widthPt * 0.5f, cy, labelZ, screen);
        } else {
            placeLabel(gfx, s.label, s.x, cy, labelZ, screen);
        }
        rx -= w + kSpacing;
    }

    // the frame rate, when asked for, left of the status items
    if (st.fps >= 0) {
        TextStyle fs = primary;
        fs.size = 12.0f;
        fs.weight = 600;
        mFps.setText(gfx, std::to_string(st.fps) + " fps", fs, dpr);
        mFps.setOpacity(1.0f);
        placeLabel(gfx, mFps, rx + kSpacing * 0.3f - mFps.widthPt * 0.5f, cy, labelZ, screen);
    } else {
        mFps.setOpacity(0.0f);
    }

    // ---- hover highlight that glides between items (and stays on an open menu's title)
    Hit h = hitTest(mPointerX, mPointerY);
    if (st.openMenu >= 0) h = { Hit::Menu, st.openMenu };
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
    float hz = kFrontZ - 0.012f;
    flatRect(gfx, mHighlight, miHighlight, screen.toWorld(mHiX.value, cy, hz), std::max(mHiW.value, 24.0f), 22.0f,
             k * screen.scaleAt(hz), mTheme.kind == Theme::Kind::Dark ? float3(0.25f) : float3(1.0f), ha * 0.55f);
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
        if (std::abs(x - p.x) <= lerp(26.0f, 42.0f, p.active.value) * 0.5f + 3.0f) return { Hit::Workspace, int(i) };
    }
    for (auto const& m : mMenus)
        if (std::abs(x - m.x) <= m.w * 0.5f + 7.0f) return { Hit::Menu, m.index };
    for (auto const& s : mStatus)
        if (s.w > 0 && std::abs(x - s.x) <= s.w * 0.5f + 7.0f) return { Hit::Status, s.index };
    return h;
}

float TopBar::bottom() const { return kBarTop + kBarH; }

// Flat rounded rectangle (fully rounded ends) of w x h points, centred at `centre`.
void TopBar::flatRect(Gfx& gfx, Entity e, MaterialInstance* mi, float3 centre, float w, float h, float unitsPerPt,
                      float3 color, float opacity) {
    float2 half{ w * 0.5f, h * 0.5f };
    float2 quadHalf = half + 1.5f;   // room for the anti-aliased edge
    mi->setParameter("quadHalf", quadHalf);
    mi->setParameter("rectHalf", half);
    mi->setParameter("radius", half.y);
    mi->setParameter("blur", 0.9f / mScreen.dpr);
    mi->setParameter("opacity", opacity);
    mi->setParameter("color", color);
    gfx.setTransform(e, mat4f::translation(centre) *
                            mat4f::scaling(float3{ quadHalf.x * 2.0f * unitsPerPt, quadHalf.y * 2.0f * unitsPerPt, 1.0f }));
    if (opacity < 0.003f) gfx.setTransform(e, mat4f::scaling(float3(0.0f)));
}

void TopBar::destroy(Gfx& gfx) {
    gfx.destroyEntity(mBar);
    gfx.destroyEntity(mBarShadow);
    gfx.destroyEntity(mHighlight);
    mFps.destroy(gfx);
    for (auto& p : mPills) {
        gfx.destroyEntity(p.entity);
        p.number.destroy(gfx);
    }
    for (auto& m : mMenus) m.label.destroy(gfx);
    for (auto& s : mStatus) { s.label.destroy(gfx); s.extra.destroy(gfx); }
    mBarBox.destroy(gfx.engine());
}

} // namespace fd
