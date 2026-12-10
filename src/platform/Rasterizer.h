#pragma once

#include "wm/Types.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fd {

// Premultiplied RGBA8, first row = top of the image.
struct Bitmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
    bool empty() const { return width == 0 || height == 0; }
};

struct RGBA { float r = 0, g = 0, b = 0, a = 1; };   // sRGB, straight alpha

struct TextStyle {
    float size = 13.0f;      // points
    int weight = 500;        // 100..900
    RGBA color;
    bool monospacedDigits = true;
    RGBA background{ 0, 0, 0, 0 };   // optional rounded "pill" behind the text
    float padX = 0, padY = 0;        // points, used with background
};

// What a mock client draws into its surface (stand-in for a real wl_buffer).
struct AppContentSpec {
    std::string appId, title;
    std::string screenshot;   // image file to show instead of the drawn mock, if it exists
    int width = 0, height = 0; // device pixels
    float scale = 1.0f;        // device pixels per point
    bool dark = false;         // the desktop prefers a dark colour scheme
};

// Turns strings, symbols and icon specs into bitmaps. The macOS implementation uses
// CoreText/AppKit; a Linux build would back this with FreeType + an icon theme.
class Rasterizer {
public:
    virtual ~Rasterizer() = default;
    virtual Bitmap text(std::string const& utf8, TextStyle const& style, float scale) = 0;
    virtual Bitmap symbol(std::string const& name, float pointSize, int weight, RGBA color, float scale) = 0;
    virtual Bitmap appIcon(AppInfo const& app, int pixels) = 0;
    // An image file (jpg, png, ...) decoded to RGBA, scaled down to at most maxPx on its long
    // side. Empty if it can't be read.
    virtual Bitmap image(std::string const& path, int maxPx) = 0;
    // The title bar a fullscreen window reveals at the top edge: background, traffic lights
    // (macOS positions: 18 + 20 * i points from the left, radius 6) and the centred title.
    virtual Bitmap titleStrip(std::string const& title, int width, int height, float scale, bool dark) = 0;
    // A mock application's window content, drawn at exactly width x height device pixels.
    virtual Bitmap appContent(AppContentSpec const& spec) = 0;
    virtual bool writePng(std::string const& path, int w, int h, uint8_t const* rgba) = 0;
};

std::unique_ptr<Rasterizer> createPlatformRasterizer();

} // namespace fd
