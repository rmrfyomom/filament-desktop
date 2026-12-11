#pragma once

#include "shell/Rasterizer.h"

#include <memory>

namespace fd {

// Text, symbols, icons and images for the compositor: Pango/Cairo for text, librsvg for SVG
// icons (SF Symbol names are mapped to Adwaita symbolic icons), gdk-pixbuf for images.
std::unique_ptr<Rasterizer> createLinuxRasterizer();

} // namespace fd
