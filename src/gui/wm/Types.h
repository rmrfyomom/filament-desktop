#pragma once

#include <cstdint>
#include <string>

namespace fd {

using WindowId = uint32_t;
constexpr WindowId kNoWindow = 0;

// Logical points, origin top-left, y down: the coordinate space a Wayland compositor works in.
struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float cx() const { return x + w * 0.5f; }
    float cy() const { return y + h * 0.5f; }
    bool operator==(Rect const&) const = default;
};

enum class IconShape { RoundedSquare, Circle, Hexagon, Squircle, Diamond, Bare };

// Static description of an installed application (would come from .desktop files on Linux).
struct AppInfo {
    std::string id;
    std::string name;
    std::string symbol;            // SF Symbol name used for the icon art
    unsigned colorA = 0x5b8cff;    // icon gradient (sRGB hex)
    unsigned colorB = 0x3a5bd9;
    IconShape shape = IconShape::RoundedSquare;
    float defaultW = 760, defaultH = 480;
    // Where the real icon comes from: an application bundle on macOS (an icon-theme name
    // from the .desktop file on Linux). "@trash" asks for the system trash icon. Empty or
    // missing -> generated art from symbol/colours/shape above.
    std::string iconPath;
    // The app asks for fullscreen as it maps its first window (a game, a video player):
    // xdg_toplevel.set_fullscreen before the first commit.
    bool fullscreen = false;
    // Real systems: the command that starts it, and the Wayland app_id its windows carry
    // (how a new toplevel finds its dock entry). Unused by the mock clients.
    std::string exec;
    std::string waylandAppId;
};

} // namespace fd
