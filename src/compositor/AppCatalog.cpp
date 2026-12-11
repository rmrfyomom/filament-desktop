#include "AppCatalog.h"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace fd {
namespace {

std::string trim(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

AppInfo makeApp(std::string id, std::string name, std::string exec, std::string icon, std::string appId) {
    AppInfo a;
    a.id = std::move(id);
    a.name = std::move(name);
    a.exec = std::move(exec);
    a.iconPath = std::move(icon);
    a.waylandAppId = std::move(appId);
    a.symbol = "terminal.fill";
    a.shape = IconShape::Squircle;
    a.defaultW = 860;
    a.defaultH = 540;
    return a;
}

} // namespace

std::vector<AppInfo> loadDock() {
    std::vector<std::string> paths;
    if (char const* x = getenv("XDG_CONFIG_HOME")) paths.push_back(std::string(x) + "/filament-desktop/dock.conf");
    if (char const* h = getenv("HOME")) paths.push_back(std::string(h) + "/.config/filament-desktop/dock.conf");
    paths.push_back("/etc/filament-desktop/dock.conf");
    for (std::string const& p : paths) {
        std::ifstream f(p);
        if (!f) continue;
        std::vector<AppInfo> apps;
        for (std::string line; std::getline(f, line);) {
            line = trim(line);
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> fields;
            std::stringstream ss(line);
            for (std::string part; std::getline(ss, part, '|');) fields.push_back(trim(part));
            fields.resize(5);
            if (fields[0].empty()) continue;
            apps.push_back(makeApp(fields[0], fields[1].empty() ? fields[0] : fields[1], fields[2], fields[3], fields[4]));
        }
        return apps;
    }
    return { makeApp("ghostty", "Ghostty", "ghostty", "com.mitchellh.ghostty", "com.mitchellh.ghostty") };
}

} // namespace fd
