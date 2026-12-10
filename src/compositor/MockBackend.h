#pragma once

#include "compositor/ClientBackend.h"

#include <map>
#include <string>
#include <vector>

namespace fd {

class Gfx;
class Rasterizer;

// Pretends to be a set of well-behaved clients: launching creates a toplevel right away,
// a close request is honoured on the next dispatch, configure sizes are acknowledged and
// each client "renders" its surface (a drawn mock UI, or a screenshot from
// Resources/screens/<app>.png) at exactly the configured size and output scale.
class MockBackend final : public ClientBackend {
public:
    MockBackend(WindowManager& wm, Gfx& gfx, Rasterizer& raster, std::string resources)
        : mWm(wm), mGfx(gfx), mRaster(raster), mResources(std::move(resources)) {}
    ~MockBackend() override;

    void dispatch() override;
    void launch(AppInfo const& app) override;
    void configure(WindowId id, float w, float h) override;
    void setActivated(WindowId id, bool active) override {}
    void requestClose(WindowId id) override { mPendingClose.push_back(id); }
    void setOutputScale(float scale) override { mScale = scale; }
    void setPreferDark(bool dark) override { mDark = dark; }
    filament::Texture* contentTexture(WindowId id) override;

private:
    struct Surface {
        float w = 0, h = 0;                    // configured, points
        filament::Texture* tex = nullptr;
        int texW = 0, texH = 0;
        bool dark = false;
    };
    void render(WindowId id, Surface& s);

    WindowManager& mWm;
    Gfx& mGfx;
    Rasterizer& mRaster;
    std::string mResources;
    std::vector<WindowId> mPendingClose;
    std::map<std::string, int> mLaunchCount;
    std::map<WindowId, Surface> mSurfaces;
    struct Retired { filament::Texture* tex; int frames; };
    std::vector<Retired> mRetired;              // kept until the close animation is over
    float mScale = 1.0f;
    bool mDark = false;
};

} // namespace fd
