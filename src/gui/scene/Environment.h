#pragma once

#include "scene/Gfx.h"
#include "scene/Theme.h"

namespace filament { class IndirectLight; class Skybox; }

namespace fd {

// Procedural lighting: a pastel sky for the backdrop, the same sky plus soft studio panels
// for reflections (that's what makes the glass sparkle), and a warm sun with soft shadows.
// Everything is generated from the Theme, so switching themes means regenerating this.
class Environment {
public:
    void create(Gfx& gfx, Theme const& theme);
    void destroy(Gfx& gfx);
    filament::IndirectLight* indirectLight() const { return mIbl; }
    filament::Skybox* skybox() const { return mSkybox; }
    Entity sun() const { return mSun; }

private:
    filament::IndirectLight* mIbl = nullptr;
    filament::Skybox* mSkybox = nullptr;
    filament::Texture* mReflections = nullptr;
    filament::Texture* mIrradiance = nullptr;
    filament::Texture* mSkyCube = nullptr;
    Entity mSun;
};

} // namespace fd
