#include "shell/Settings.h"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace fd {
namespace {
namespace fs = std::filesystem;
constexpr const char* keys[] = { "theme", "scale", "msaa", "fxaa", "fps", "terminal", "wifi", "bluetooth", "audio", "monitor" };
constexpr const char* names[] = { "Theme", "Interface scale", "MSAA (4×)", "FXAA", "Show FPS", "Default terminal",
                                  "Wi-Fi", "Bluetooth", "Volume", "System monitor" };
const std::vector<std::string> choices[] = {
    { "Light", "Dark", "Dynamic" }, {}, {}, {}, {},
    { "ghostty", "foot", "kitty", "alacritty" }, { "nmtui", "nmcli" },
    { "bluetui", "bluetoothctl" }, { "pulsemixer", "alsamixer" }, { "btop", "top" }
};
fs::path configFile() {
    const char* config = getenv("XDG_CONFIG_HOME");
    const char* home = getenv("HOME");
    if (config && *config) return fs::path(config) / "filament-desktop/settings.conf";
    if (home && *home) return fs::path(home) / ".config/filament-desktop/settings.conf";
    return {};
}
float rowHeight(float h) { return std::min(43.f, (h - 48) / float(Settings::Count)); }
} // namespace

bool Settings::dark() const {
    auto now = std::time(nullptr);
    return theme == "Dynamic" ? night(std::localtime(&now)->tm_hour) : theme == "Dark";
}

void Settings::load() {
    std::ifstream in(configFile());
    for (std::string line; std::getline(in, line);) {
        auto sep = line.find('=');
        if (sep == std::string::npos) continue;
        auto key = line.substr(0, sep), value = line.substr(sep + 1);
        for (int i = 0; i < Count; ++i) {
            if (key != keys[i]) continue;
            if (i == Scale) {
                int parsed = 0;
                auto last = value.data() + value.size();
                auto [end, error] = std::from_chars(value.data(), last, parsed);
                if (end == last && error == std::errc{}) scale = std::clamp(parsed, 7, 20);
            } else if (i == Msaa) msaa = value == "1";
            else if (i == Fxaa) fxaa = value == "1";
            else if (i == Fps) fps = value == "1";
            else if (std::find(choices[i].begin(), choices[i].end(), value) != choices[i].end())
                (i == Appearance ? theme : tools[i - Terminal]) = value;
        }
    }
}

void Settings::save() {
    auto file = configFile();
    saved = false;
    if (file.empty()) return;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) return;
    auto tmp = file.string() + ".tmp";
    std::ofstream out(tmp);
    out << "theme=" << theme << "\nscale=" << scale << "\nmsaa=" << msaa << "\nfxaa=" << fxaa << "\nfps=" << fps << '\n';
    for (int i = Terminal; i < Count; ++i) out << keys[i] << '=' << tools[i - Terminal] << '\n';
    out.close();
    if (!out) return;
    fs::rename(tmp, file, ec);
    saved = !ec;
}

void Settings::change(int row, int step) {
    if (row < 0 || row >= Count || (step != -1 && step != 1)) return;
    if (row == Scale) scale = std::clamp(scale + step, 7, 20);
    else if (row == Msaa) msaa = !msaa;
    else if (row == Fxaa) fxaa = !fxaa;
    else if (row == Fps) fps = !fps;
    else {
        auto& value = row == Appearance ? theme : tools[row - Terminal];
        auto& list = choices[row];
        int n = int(list.size());
        int index = int(std::find(list.begin(), list.end(), value) - list.begin());
        value = list[(index + step + n) % n];
    }
    ++revision;
}

AppInfo Settings::launchTool(int row) const {
    AppInfo app;
    app.id = app.name = tools[0];
    app.exec = tools[0];
    if (row > Terminal) {
        auto command = tools[row - Terminal];
        if (command == "nmcli") command = "nmcli device wifi list | less";
        app.exec += (tools[0] == "foot" || tools[0] == "kitty") ? " " : " -e ";
        app.exec += "sh -c '" + command + "'";
    }
    return app;
}

float Settings::rowCenter(int row, float height) {
    return 8 + (row + 0.5f) * rowHeight(height);
}

int Settings::hit(float y, float height) const {
    float step = rowHeight(height);
    if (step <= 0 || y < 8 || y >= 8 + float(Count) * step) return -1;
    return std::min(int(Count) - 1, int((y - 8) / step));
}

Bitmap Settings::draw(Rasterizer& raster, float width, float height, float dpr, bool dark) const {
    int w = std::max(1, int(std::round(width * dpr))), h = std::max(1, int(std::round(height * dpr)));
    Bitmap image{ w, h, std::vector<uint8_t>(size_t(w) * h * 4, 255) };
    float step = rowHeight(height);
    for (int y = 0; y < h; ++y) {
        int row = hit(y / dpr, height);
        int base = dark ? 22 : 246;
        if (row >= 0 && row % 2 == 0) base += dark ? 9 : -9;
        for (int x = 0; x < w; ++x) {
            auto p = &image.pixels[(y * w + x) * 4];
            p[0] = base; p[1] = base + 1; p[2] = base + 6;
        }
    }
    auto label = [&](std::string const& text, float x, float y, bool value, float size) {
        TextStyle style;
        style.size = size;
        style.weight = value ? 600 : 500;
        style.color = value ? (dark ? RGBA{1,.55f,.78f,1} : RGBA{.1f,.31f,.68f,1})
                            : (dark ? RGBA{.95f,.95f,1,1} : RGBA{.12f,.13f,.19f,1});
        Bitmap b = raster.text(text, style, dpr);
        int left = int(std::round(x * dpr)) - (value ? b.width : 0);
        int top = int(std::round(y * dpr - b.height * .5f));
        for (int j = 0; j < b.height; ++j) for (int i = 0; i < b.width; ++i) {
            if (left+i < 0 || left+i >= w || top+j < 0 || top+j >= h) continue;
            auto src = &b.pixels[(j*b.width+i)*4];
            auto dst = &image.pixels[((top+j)*w+left+i)*4];
            for (int k = 0; k < 3; ++k) dst[k] = uint8_t(src[k] + dst[k]*(255-src[3])/255);
        }
    };
    for (int i = 0; i < Count; ++i) {
        float y = rowCenter(i, height);
        float size = std::min(14.f, step * .62f);
        label(names[i], 18, y, false, size);
        bool toggle = i >= Msaa && i <= Fps;
        std::string v = i == Appearance ? theme : i == Scale ? std::to_string(scale * 10) + "%" :
            toggle ? ((i == Msaa ? msaa : i == Fxaa ? fxaa : fps) ? "On" : "Off") : tools[i-Terminal];
        if (toggle) {
            label(v, width - 18, y, true, size);
        } else {
            label("‹", width - 134, y, true, size);
            label(v, width - 42, y, true, size);
            label("›", width - 18, y, true, size);
        }
    }
    label(saved ? "Dynamic uses dark mode from 21:00 to 06:00" : "Could not save settings", 18, 27 + float(Count)*step, false, 11);
    return image;
}
} // namespace fd
