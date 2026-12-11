#pragma once

#include "wm/Types.h"

#include <vector>

namespace fd {

// The dock's apps on a real system, from the first dock.conf found in
// $XDG_CONFIG_HOME/filament-desktop/, ~/.config/filament-desktop/, /etc/filament-desktop/.
// One app per line, fields separated by '|':
//     id | Name | command | icon (theme name or path) | Wayland app_id
// Lines starting with '#' are comments. Without a file the dock holds a terminal (Ghostty).
std::vector<AppInfo> loadDock();

} // namespace fd
