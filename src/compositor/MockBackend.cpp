#include "compositor/MockBackend.h"

#include "platform/Rasterizer.h"
#include "scene/Gfx.h"
#include "wm/WindowManager.h"

#include <cmath>
#include <sys/stat.h>

namespace fd {

MockBackend::~MockBackend() {
    for (auto& [id, s] : mSurfaces)
        if (s.tex) mGfx.engine().destroy(s.tex);
    for (auto& r : mRetired) mGfx.engine().destroy(r.tex);
}

void MockBackend::dispatch() {
    auto pending = std::move(mPendingClose);
    mPendingClose.clear();
    for (WindowId id : pending) {
        mWm.removeWindow(id);
        auto it = mSurfaces.find(id);
        if (it != mSurfaces.end()) {
            if (it->second.tex) mRetired.push_back({ it->second.tex, 120 });
            mSurfaces.erase(it);
        }
    }
    for (size_t i = 0; i < mRetired.size();) {
        if (--mRetired[i].frames <= 0) {
            mGfx.engine().destroy(mRetired[i].tex);
            mRetired.erase(mRetired.begin() + long(i));
        } else {
            ++i;
        }
    }
    // clients redraw when their size, the output scale or the colour scheme changed
    for (auto& [id, s] : mSurfaces) {
        int pw = int(std::lround(s.w * mScale)), ph = int(std::lround(s.h * mScale));
        if (pw < 1 || ph < 1) continue;
        if (!s.tex || pw != s.texW || ph != s.texH || s.dark != mDark) render(id, s);
    }
}

void MockBackend::render(WindowId id, Surface& s) {
    Window const* w = mWm.find(id);
    if (!w) return;
    AppContentSpec spec;
    spec.appId = w->appId;
    spec.title = w->title;
    spec.width = int(std::lround(s.w * mScale));
    spec.height = int(std::lround(s.h * mScale));
    spec.scale = mScale;
    spec.dark = mDark;
    std::string shot = mResources + "/screens/" + w->appId + ".png";
    struct stat st;
    if (stat(shot.c_str(), &st) == 0) spec.screenshot = shot;
    Bitmap bmp = mRaster.appContent(spec);
    if (bmp.empty()) return;
    if (s.tex && (bmp.width != s.texW || bmp.height != s.texH)) {
        // A new size needs a new texture. The old one may still be bound for this frame, and
        // freeing it now could hand its address straight to the new one (so a renderer
        // comparing pointers would miss the change): retire it for a while instead.
        mRetired.push_back({ s.tex, 120 });
        s.tex = nullptr;
    }
    mGfx.updateTexture(s.tex, bmp, false);
    s.texW = bmp.width;
    s.texH = bmp.height;
    s.dark = mDark;
}

void MockBackend::launch(AppInfo const& app) {
    int n = ++mLaunchCount[app.id];
    std::string title = n == 1 ? app.name : app.name + " — Window " + std::to_string(n);
    WindowId id = mWm.addWindow(app.id, title, app.defaultW, app.defaultH);
    if (app.fullscreen) mWm.setFullscreen(id, true);   // the client's set_fullscreen
}

void MockBackend::configure(WindowId id, float w, float h) {
    Surface& s = mSurfaces[id];
    s.w = w;
    s.h = h;
}

filament::Texture* MockBackend::contentTexture(WindowId id) {
    auto it = mSurfaces.find(id);
    return it == mSurfaces.end() ? nullptr : it->second.tex;
}

} // namespace fd
