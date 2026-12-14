// c++ -std=c++20 -Isrc/gui tests/settings.cpp src/gui/shell/Settings.cpp -o build/settings-test
#include "shell/Settings.h"

#include <cassert>
#include <cstdlib>
#include <unistd.h>
#include <filesystem>
#include <fstream>

int main() {
    using fd::Settings;
    namespace fs = std::filesystem;
    char dir[] = "/tmp/filament-settings.XXXXXX";
    if (!mkdtemp(dir) || setenv("XDG_CONFIG_HOME", dir, 1)) return 1;

    assert(Settings::night(21) && Settings::night(0) && Settings::night(5));
    assert(!Settings::night(6) && !Settings::night(20));
    Settings s;
    s.load();
    assert(s.theme == "Light" && !s.fps);
    assert(s.hit(0, 478) == -1 && s.hit(478, 478) == -1);
    for (int i = 0; i < Settings::Count; ++i) assert(s.hit(29 + i * 43, 478) == i);
    for (float height : { 168.f, 355.f, 478.f, 900.f })
        for (int row = 0; row < Settings::Count; ++row)
            assert(s.hit(Settings::rowCenter(row, height), height) == row);
    s.change(Settings::Appearance, -1);
    s.change(Settings::Fps, 1);
    s.change(Settings::Terminal, 1);
    s.change(Settings::Bluetooth, -1);
    for (int i = 0; i < 40; ++i) s.change(Settings::Scale, 1);
    s.save();
    assert(s.saved);

    Settings restored;
    restored.load();
    assert(restored.theme == "Dynamic" && restored.fps && restored.scale == 20);
    assert(restored.launchTool(Settings::Terminal).exec == "foot");
    assert(restored.launchTool(Settings::Bluetooth).exec == "foot sh -c 'bluetoothctl'");
    auto file = fs::path(dir) / "filament-desktop/settings.conf";
    std::ofstream(file) << "theme=bad\nscale=no\nterminal=bad\nwifi=bad\n";
    Settings defaults;
    defaults.load();
    assert(defaults.scale == 10 && defaults.theme == "Light");
    assert(defaults.launchTool(Settings::Wifi).exec == "ghostty -e sh -c 'nmtui'");
    fs::remove(file);
    fs::remove(file.parent_path());
    fs::remove(dir);
}
