#pragma once

#include "scene/Gfx.h"
#include "scene/Screen.h"

#include <math/mat4.h>

#include <cmath>

namespace fd {

// A textured quad showing rasterized text or a symbol. Size follows the bitmap, so text is
// pixel-exact at depth 0 for the current display density.
class Label {
public:
    // crisp: drawn by the overlay view (native resolution, no tone mapping or bloom) with the
    // window content material, so the rasterized pixels reach the screen exactly as they are;
    // place it with crispCenter() so its texels land on device pixels.
    void create(Gfx& gfx, Entity parent = {}, uint8_t priority = 4, bool crisp = false) {
        mCrisp = crisp;
        if (crisp) {
            mi = gfx.instance(Mat::Content);
            mi->setParameter("gain", 1.0f);
            mi->setParameter("opacity", 1.0f);
            mi->setParameter("raw", 0.0f);
            mi->setParameter("radiusPx", 0.0f);
            mi->setParameter("sizePx", float2(1.0f));
        } else {
            mi = gfx.instance(Mat::Sprite);
            mi->setParameter("color", float4(1.0f));
            mi->setParameter("exposureComp", 1.0f);
        }
        mi->setParameter("image", gfx.whiteTexture(), gfx.sampler(false));
        entity = gfx.createRenderable(gfx.quad, mi, { .priority = priority, .culling = !crisp, .overlay = crisp }, parent);
    }

    // Returns true if the content changed.
    bool setText(Gfx& gfx, std::string const& text, TextStyle const& style, float dpr) {
        std::string key = "t:" + text + std::to_string(style.size) + std::to_string(style.weight) +
                          std::to_string(style.color.r + style.color.g * 3 + style.color.b * 7 + style.color.a * 11) +
                          std::to_string(dpr);
        if (key == mKey) return false;
        mKey = key;
        setBitmap(gfx, gfx.raster().text(text, style, dpr), dpr);
        return true;
    }

    bool setSymbol(Gfx& gfx, std::string const& name, float pt, int weight, RGBA color, float dpr) {
        std::string key = "s:" + name + std::to_string(pt) + std::to_string(weight) +
                          std::to_string(color.r + color.g * 3 + color.b * 7 + color.a * 11) + std::to_string(dpr);
        if (key == mKey) return false;
        mKey = key;
        setBitmap(gfx, gfx.raster().symbol(name, pt, weight, color, dpr), dpr);
        return true;
    }

    void setBitmap(Gfx& gfx, Bitmap const& bmp, float dpr, bool mipmaps = false) {
        if (bmp.empty()) return;
        gfx.updateTexture(tex, bmp, mipmaps);
        mi->setParameter("image", tex, gfx.sampler(mipmaps));
        if (mCrisp) mi->setParameter("sizePx", float2{ float(bmp.width), float(bmp.height) });
        widthPt = bmp.width / dpr;
        heightPt = bmp.height / dpr;
    }

    void setOpacity(float a) {
        if (a == mOpacity) return;
        mOpacity = a;
        if (mCrisp) mi->setParameter("opacity", a);
        else mi->setParameter("color", float4(a));
    }

    // The centre nearest to (cx, cy) that puts the label's top-left corner on a device pixel
    // (a crisp label then shows one texel per pixel).
    float2 crispCenter(float cx, float cy, float dpr) const {
        auto snap = [dpr](float v) { return std::round(v * dpr) / dpr; };
        return { snap(cx - widthPt * 0.5f) + widthPt * 0.5f, snap(cy - heightPt * 0.5f) + heightPt * 0.5f };
    }

    // Local transform placing the label centre at `center` (in the parent's space), with the
    // given world-units-per-point scale.
    mat4f transformAt(float3 center, float unitsPerPt) const {
        return mat4f::translation(center) *
               mat4f::scaling(float3(widthPt * unitsPerPt, heightPt * unitsPerPt, 1.0f));
    }

    void destroy(Gfx& gfx) {
        // entity, then material instance, then texture: a live instance must not name a dead texture
        if (entity) gfx.destroyEntity(entity);
        gfx.release(mi);
        if (tex) gfx.engine().destroy(tex);
        entity = {};
        mi = nullptr;
        tex = nullptr;
    }

    Entity entity;
    filament::MaterialInstance* mi = nullptr;
    filament::Texture* tex = nullptr;
    float widthPt = 0, heightPt = 0;

private:
    std::string mKey;
    float mOpacity = 1.0f;
    bool mCrisp = false;
};

} // namespace fd
