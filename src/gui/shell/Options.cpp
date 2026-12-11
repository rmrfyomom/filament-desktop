#include "shell/Options.h"

#include <cstdlib>

namespace fd {

ShellOptions parseShellOptions(int argc, char** argv, std::vector<std::string>& unknown) {
    ShellOptions o;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--autoplay") o.autoplay = true;
        else if (a == "--quit") o.quitAfterScreenshot = true;
        else if (a == "--screenshot" && i + 1 < argc) o.screenshotPath = argv[++i];
        else if (a == "--launch" && i + 1 < argc) o.launch.push_back(argv[++i]);   // app id[:fullscreen]
        else if (a == "--at" && i + 1 < argc) {
            // comma separated list of times in seconds
            o.screenshotAt.clear();
            std::string list = argv[++i];
            size_t pos = 0;
            while (pos <= list.size()) {
                size_t next = list.find(',', pos);
                if (next == std::string::npos) next = list.size();
                o.screenshotAt.push_back(float(std::atof(list.substr(pos, next - pos).c_str())));
                pos = next + 1;
            }
        } else {
            unknown.push_back(a);
        }
    }
    return o;
}

} // namespace fd
