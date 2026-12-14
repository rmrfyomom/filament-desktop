#pragma once
#include "shell/Rasterizer.h"
#include <array>

namespace fd {

// Owned by the shell. The window layer owns the bitmap texture, including during close.
struct Settings {
    enum Row { Appearance, Scale, Msaa, Fxaa, Fps, Terminal, Wifi, Bluetooth, Audio, Monitor, Count };
    bool msaa = false, fxaa = false, fps = false;
    int scale = 10;
    std::string theme = "Light";
    std::array<std::string, 5> tools{ "ghostty", "nmtui", "bluetui", "pulsemixer", "btop" };
    WindowId window = 0;
    unsigned revision = 1;
    bool saved = true;
    static bool night(int hour) { return hour >= 21 || hour < 6; }
    bool dark() const;
    void load();
    void save();
    void change(int row, int step);
    static float rowCenter(int row, float height);
    int hit(float y, float height) const;
    Bitmap draw(Rasterizer& raster, float width, float height, float dpr, bool dark) const;
    AppInfo launchTool(int row) const;
};

} // namespace fd
