#include "scene/MenuPanel.h"

#include "util/Anim.h"

#include <algorithm>
#include <cmath>

namespace fd {
namespace {

constexpr float kMarginPt = 16.0f;   // around the panel, in the picture: room for its shadow
constexpr float kPadPt = 5.0f;       // inside the panel, above the first row and below the last
constexpr float kRowH = 22.0f, kSepH = 9.0f;
constexpr float kInsetPt = 14.0f;    // text from the panel's sides
constexpr float kRadiusPt = 9.0f;
constexpr float kPanelZ = 3.12f;     // just in front of the menu bar

// premultiplied RGBA8 (sRGB) painting
struct Canvas {
    Bitmap& b;
    void over(int x, int y, float r, float g, float bl, float a) {   // straight colour, coverage a
        if (x < 0 || y < 0 || x >= b.width || y >= b.height || a <= 0.0f) return;
        uint8_t* p = &b.pixels[(size_t(y) * b.width + x) * 4];
        float k = 1.0f - a;
        p[0] = uint8_t(std::lround(std::min(255.0f, r * a * 255.0f + p[0] * k)));
        p[1] = uint8_t(std::lround(std::min(255.0f, g * a * 255.0f + p[1] * k)));
        p[2] = uint8_t(std::lround(std::min(255.0f, bl * a * 255.0f + p[2] * k)));
        p[3] = uint8_t(std::lround(std::min(255.0f, a * 255.0f + p[3] * k)));
    }
    // a rounded rectangle (pixels), anti-aliased; `soft` blurs its edge over that many pixels
    void roundRect(float x0, float y0, float x1, float y1, float r, float4 c, float soft = 1.0f) {
        float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
        int ix0 = int(std::floor(x0 - soft)), ix1 = int(std::ceil(x1 + soft));
        int iy0 = int(std::floor(y0 - soft)), iy1 = int(std::ceil(y1 + soft));
        for (int y = iy0; y < iy1; ++y)
            for (int x = ix0; x < ix1; ++x) {
                float qx = std::abs(x + 0.5f - cx) - hx + r, qy = std::abs(y + 0.5f - cy) - hy + r;
                float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
                float a = soft <= 1.0f ? clamp01(0.5f - d) : 1.0f - smoothstep(-soft * 0.5f, soft, d);
                over(x, y, c.x, c.y, c.z, c.w * a);
            }
    }
    // a rounded rectangle's outline, one pixel wide
    void outline(float x0, float y0, float x1, float y1, float r, float4 c) {
        float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
        for (int y = int(y0) - 1; y < int(y1) + 1; ++y)
            for (int x = int(x0) - 1; x < int(x1) + 1; ++x) {
                float qx = std::abs(x + 0.5f - cx) - hx + r, qy = std::abs(y + 0.5f - cy) - hy + r;
                float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
                over(x, y, c.x, c.y, c.z, c.w * clamp01(1.0f - std::abs(d + 0.5f)));
            }
    }
    // another premultiplied picture, its top-left corner at (x, y)
    void draw(Bitmap const& s, int x, int y) {
        for (int j = 0; j < s.height; ++j)
            for (int i = 0; i < s.width; ++i) {
                int dx = x + i, dy = y + j;
                if (dx < 0 || dy < 0 || dx >= b.width || dy >= b.height) continue;
                uint8_t const* sp = &s.pixels[(size_t(j) * s.width + i) * 4];
                if (!sp[3]) continue;
                uint8_t* p = &b.pixels[(size_t(dy) * b.width + dx) * 4];
                float k = 1.0f - sp[3] / 255.0f;
                for (int c = 0; c < 4; ++c) p[c] = uint8_t(std::min(255.0f, sp[c] + p[c] * k + 0.5f));
            }
    }
};

float4 srgba(unsigned rgb, float a) {
    return { ((rgb >> 16) & 0xff) / 255.0f, ((rgb >> 8) & 0xff) / 255.0f, (rgb & 0xff) / 255.0f, a };
}

} // namespace

void MenuPanel::create(Gfx& gfx) {
    mLabel.create(gfx, {}, 7, true);
    gfx.setVisible(mLabel.entity, false);
}

void MenuPanel::destroy(Gfx& gfx) { mLabel.destroy(gfx); }

void MenuPanel::open(int owner, std::vector<MenuItem> items, float x, float y, bool alignRight) {
    if (owner != mOwner) mOpacity = 0.0f;
    mOwner = owner;
    mItems = std::move(items);
    mAnchorX = x;
    mAlignRight = alignRight;
    mX = x;
    mY = y;
    mHover = -1;
    mDirty = true;
}

void MenuPanel::setItems(std::vector<MenuItem> items) {
    mItems = std::move(items);
    mDirty = true;
}

MenuPanel::Hit MenuPanel::hitTest(float x, float y) const {
    Hit h;
    if (!isOpen() || x < mX || x > mX + mW || y < mY || y > mY + mH) return h;
    h.inside = true;
    for (size_t i = 0; i < mRows.size(); ++i) {
        MenuItem const& it = mItems[i];
        if (it.kind == MenuItem::Separator || it.kind == MenuItem::Info || !it.enabled) continue;
        if (y < mY + mRows[i].y || y >= mY + mRows[i].y + mRows[i].h) continue;
        h.item = int(i);
        if (it.kind == MenuItem::Stepper) {
            float right = mX + mW - kInsetPt;
            if (x > right - 20.0f) h.part = 1;
            else if (x > right - 90.0f && x < right - 62.0f) h.part = -1;
        }
    }
    return h;
}

Bitmap const& MenuPanel::text(Gfx& gfx, std::string const& s, float size, int weight, float4 c, float dpr) {
    std::string key = s + "|" + std::to_string(size) + "|" + std::to_string(weight) + "|" + std::to_string(c.x) +
                      std::to_string(c.y) + std::to_string(c.z) + std::to_string(c.w) + "|" + std::to_string(dpr);
    auto it = mTextCache.find(key);
    if (it != mTextCache.end()) return it->second;
    if (mTextCache.size() > 400) mTextCache.clear();
    TextStyle ts;
    ts.size = size;
    ts.weight = weight;
    ts.color = { c.x, c.y, c.z, c.w };
    ts.monospacedDigits = false;
    return mTextCache[key] = gfx.raster().text(s, ts, dpr);
}

void MenuPanel::compose(Gfx& gfx, Theme const& theme, float dpr) {
    bool dark = theme.kind == Theme::Kind::Dark;
    float4 primary = theme.textPrimary, secondary = theme.textSecondary;
    float4 disabled{ secondary.x, secondary.y, secondary.z, secondary.w * 0.5f };
    float4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
    // the selection: macOS blue on light, the theme's hot pink on dark
    float4 select = dark ? srgba(0xd61f5f, 1.0f) : srgba(0x2a6ff0, 1.0f);

    // layout (points)
    mRows.clear();
    float y = kPadPt, wantW = 190.0f;
    for (MenuItem const& it : mItems) {
        float h = it.kind == MenuItem::Separator ? kSepH : kRowH;
        mRows.push_back({ y, h });
        y += h;
        if (it.kind == MenuItem::Separator) continue;
        float lw = text(gfx, it.label, 13.0f, 400, primary, dpr).width / dpr;
        float dw = it.detail.empty() ? 0.0f : text(gfx, it.detail, 13.0f, 400, secondary, dpr).width / dpr;
        if (it.kind == MenuItem::Toggle) dw = 34.0f;
        if (it.kind == MenuItem::Stepper) dw = 92.0f;
        wantW = std::max(wantW, kInsetPt * 2.0f + lw + 28.0f + dw);
    }
    mW = std::round(wantW);
    mH = y + kPadPt;
    mX = mAlignRight ? mAnchorX - mW : mAnchorX;

    // the picture: the panel and a margin for its shadow, in whole device pixels
    int W = int(std::ceil((mW + 2.0f * kMarginPt) * dpr)), H = int(std::ceil((mH + 2.0f * kMarginPt) * dpr));
    Bitmap b;
    b.width = W;
    b.height = H;
    b.pixels.assign(size_t(W) * H * 4, 0);
    Canvas cv{ b };
    float m = kMarginPt * dpr, r = kRadiusPt * dpr;
    float px0 = m, py0 = m, px1 = m + mW * dpr, py1 = m + mH * dpr;
    cv.roundRect(px0, py0 + 5.0f * dpr, px1, py1 + 5.0f * dpr, r, { 0, 0, 0, dark ? 0.5f : 0.22f }, 14.0f * dpr);
    cv.roundRect(px0, py0, px1, py1, r, dark ? srgba(0x26252b, 0.97f) : srgba(0xf6f6f9, 0.97f));
    cv.outline(px0, py0, px1, py1, r, dark ? float4{ 1, 1, 1, 0.14f } : float4{ 0, 0, 0, 0.12f });

    auto rowText = [&](std::string const& s, float4 c, float xPt, float midPt, bool alignRight) {
        Bitmap const& t = text(gfx, s, 13.0f, 400, c, dpr);
        float x = m + xPt * dpr - (alignRight ? float(t.width) : 0.0f);
        cv.draw(t, int(std::lround(x)), int(std::lround(m + midPt * dpr - t.height * 0.5f)));
    };
    for (size_t i = 0; i < mItems.size(); ++i) {
        MenuItem const& it = mItems[i];
        Row const& row = mRows[i];
        float mid = row.y + row.h * 0.5f;
        if (it.kind == MenuItem::Separator) {
            float sy = std::round((m + mid * dpr)) + 0.5f;
            cv.roundRect(px0 + 10.0f * dpr, sy - 0.5f, px1 - 10.0f * dpr, sy + 0.5f, 0.0f,
                         dark ? float4{ 1, 1, 1, 0.12f } : float4{ 0, 0, 0, 0.1f });
            continue;
        }
        bool hot = int(i) == mHover && it.enabled && it.kind != MenuItem::Info &&
                   (it.kind != MenuItem::Stepper || mHoverPart != 0);
        if (hot && it.kind != MenuItem::Stepper)
            cv.roundRect(px0 + 5.0f * dpr, m + (row.y + 1.0f) * dpr, px1 - 5.0f * dpr, m + (row.y + row.h - 1.0f) * dpr,
                         5.0f * dpr, select);
        float4 lc = !it.enabled ? disabled : (hot && it.kind != MenuItem::Stepper ? white : primary);
        float4 dc = !it.enabled ? disabled : (hot && it.kind != MenuItem::Stepper ? white : secondary);
        rowText(it.label, it.kind == MenuItem::Info ? secondary : lc, kInsetPt, mid, false);
        float right = mW - kInsetPt;
        if ((it.kind == MenuItem::Action || it.kind == MenuItem::Info) && !it.detail.empty())
            rowText(it.detail, it.kind == MenuItem::Info ? primary : dc, right, mid, true);
        if (it.kind == MenuItem::Toggle) {
            // a switch: a track with a knob, on to the right
            float tw = 30.0f, th = 17.0f;
            float x0 = m + (right - tw) * dpr, y0 = m + (mid - th * 0.5f) * dpr;
            float4 track = it.on ? (dark ? srgba(0xff2a6d, 1.0f) : srgba(0x34c759, 1.0f))
                                 : (dark ? float4{ 1, 1, 1, 0.18f } : float4{ 0, 0, 0, 0.13f });
            cv.roundRect(x0, y0, x0 + tw * dpr, y0 + th * dpr, th * 0.5f * dpr, track);
            float kx = it.on ? x0 + (tw - th) * dpr : x0;
            cv.roundRect(kx + 2.0f * dpr, y0 + 2.0f * dpr, kx + (th - 2.0f) * dpr, y0 + (th - 2.0f) * dpr,
                         (th * 0.5f - 2.0f) * dpr, { 1, 1, 1, 1 });
        }
        if (it.kind == MenuItem::Stepper) {
            // −  value  +  (round buttons, the hovered one highlighted)
            auto button = [&](float cxPt, std::string const& sym, bool lit) {
                float d = 20.0f;
                float x0 = m + (cxPt - d * 0.5f) * dpr, y0 = m + (mid - d * 0.5f) * dpr;
                cv.roundRect(x0, y0, x0 + d * dpr, y0 + d * dpr, d * 0.5f * dpr,
                             lit ? select : (dark ? float4{ 1, 1, 1, 0.12f } : float4{ 0, 0, 0, 0.08f }));
                Bitmap const& t = text(gfx, sym, 14.0f, 600, lit ? white : primary, dpr);
                cv.draw(t, int(std::lround(m + cxPt * dpr - t.width * 0.5f)), int(std::lround(m + mid * dpr - t.height * 0.5f)));
            };
            button(right - 10.0f, "+", hot && mHoverPart > 0);
            button(right - 76.0f, "−", hot && mHoverPart < 0);
            Bitmap const& t = text(gfx, it.detail, 13.0f, 500, primary, dpr);
            cv.draw(t, int(std::lround(m + (right - 43.0f) * dpr - t.width * 0.5f)),
                    int(std::lround(m + mid * dpr - t.height * 0.5f)));
        }
    }
    mLabel.setBitmap(gfx, b, dpr);
}

void MenuPanel::update(Gfx& gfx, float dt, Screen const& screen, Theme const& theme) {
    if (!isOpen()) {
        if (mOpacity > 0.0f) {
            mOpacity = 0.0f;
            gfx.setVisible(mLabel.entity, false);
        }
        return;
    }
    Hit h = hitTest(mPointerX, mPointerY);
    if (h.item != mHover || h.part != mHoverPart) {
        mHover = h.item;
        mHoverPart = h.part;
        mDirty = true;
    }
    if (screen.dpr != mDpr || theme.kind != mThemeKind) {
        mDpr = screen.dpr;
        mThemeKind = theme.kind;
        mDirty = true;
    }
    if (mDirty) {
        compose(gfx, theme, screen.dpr);
        mDirty = false;
    }
    // keep it on screen
    mX = std::clamp(mX, 4.0f, std::max(4.0f, screen.wPt - mW - 4.0f));
    if (mOpacity == 0.0f) gfx.setVisible(mLabel.entity, true);
    mOpacity = std::min(1.0f, mOpacity + dt / 0.08f);
    mLabel.setOpacity(mOpacity);
    float2 c = mLabel.crispCenter(mX - kMarginPt + mLabel.widthPt * 0.5f, mY - kMarginPt + mLabel.heightPt * 0.5f,
                                  screen.dpr);
    gfx.setTransform(mLabel.entity, mLabel.transformAt(screen.toWorld(c.x, c.y, kPanelZ),
                                                       kUnitsPerPt * screen.scaleAt(kPanelZ)));
}

} // namespace fd
