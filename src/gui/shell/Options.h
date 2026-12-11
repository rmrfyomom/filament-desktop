#pragma once

#include "shell/Shell.h"

#include <string>
#include <vector>

namespace fd {

// The options every host understands (--autoplay, --screenshot, --at, --quit, --launch).
// Arguments it doesn't know are returned for the host to handle.
ShellOptions parseShellOptions(int argc, char** argv, std::vector<std::string>& unknown);

} // namespace fd
