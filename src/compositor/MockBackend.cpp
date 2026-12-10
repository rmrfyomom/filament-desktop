#include "compositor/MockBackend.h"

#include "wm/WindowManager.h"

namespace fd {

void MockBackend::dispatch() {
    auto pending = std::move(mPendingClose);
    mPendingClose.clear();
    for (WindowId id : pending) mWm.removeWindow(id);
}

void MockBackend::launch(AppInfo const& app) {
    int n = ++mLaunchCount[app.id];
    std::string title = n == 1 ? app.name : app.name + " — Window " + std::to_string(n);
    mWm.addWindow(app.id, title, app.defaultW, app.defaultH);
}

} // namespace fd
