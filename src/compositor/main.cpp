// Filament Desktop as a Wayland compositor: run it from a login on a virtual terminal.
//   filament-desktop [--launch app[:fullscreen]]... [--autoplay]
//                    [--screenshot out.png [--at t1,t2,...] [--quit]]
// Environment: FD_QUALITY=low (software rendering), FD_RENDER=cpu (no GPU path), FD_SCALE=2 (HiDPI),
// FD_APP_SOFTWARE_GL=1 (apps launched get software OpenGL), FD_PERF=1 (frame rate), FD_DEBUG=1 (wlroots logs),
// XKB_DEFAULT_LAYOUT etc. for the keyboard, XCURSOR_THEME for the cursor.
#include "AppCatalog.h"
#include "Session.h"
#include "shell/Options.h"
#include "shell/Shell.h"

#include <cstdio>
#include <cstdlib>
#include <exception>

int main(int argc, char** argv) {
    std::set_terminate([] {
        if (auto e = std::current_exception()) {
            try { std::rethrow_exception(e); }
            catch (std::exception const& x) { std::fprintf(stderr, "fatal: %s\n", x.what()); }
            catch (...) { std::fprintf(stderr, "fatal: unknown exception\n"); }
        }
        std::fflush(stderr);
        std::abort();
    });
    setvbuf(stdout, nullptr, _IOLBF, 0);   // log lines as they come (a file, the journal)
    std::vector<std::string> rest;
    fd::ShellOptions options = fd::parseShellOptions(argc, argv, rest);
    for (auto const& a : rest) std::fprintf(stderr, "filament-desktop: ignoring unknown argument %s\n", a.c_str());

    fd::Session session;
    if (!session.start()) {
        std::fprintf(stderr, "filament-desktop: could not start the session (run it from a login on a "
                             "virtual terminal, with a seat: logind or seatd)\n");
        return 1;
    }
    session.setApps(fd::loadDock());
    std::printf("filament-desktop: WAYLAND_DISPLAY=%s\n", session.socketName().c_str());

    // Filament renders off screen through EGL without any window system. Mesa's threaded GL
    // is off for it: it crashed compiling shaders (a client's own GL is left alone).
    setenv("EGL_PLATFORM", "surfaceless", 1);
    setenv("mesa_glthread", "false", 0);
    fd::Shell shell;
    if (!shell.init(session, options)) {
        std::fprintf(stderr, "filament-desktop: could not initialise the renderer\n");
        return 1;
    }
    session.run(shell);
    shell.shutdown();
    return 0;
}
