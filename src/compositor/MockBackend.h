#pragma once

#include "compositor/ClientBackend.h"

#include <map>
#include <string>
#include <vector>

namespace fd {

// Pretends to be a set of well-behaved clients: launching creates a toplevel right away,
// a close request is honoured on the next dispatch, configure sizes are acknowledged.
class MockBackend final : public ClientBackend {
public:
    explicit MockBackend(WindowManager& wm) : mWm(wm) {}

    void dispatch() override;
    void launch(AppInfo const& app) override;
    void configure(WindowId id, float w, float h) override {}
    void setActivated(WindowId id, bool active) override {}
    void requestClose(WindowId id) override { mPendingClose.push_back(id); }

private:
    WindowManager& mWm;
    std::vector<WindowId> mPendingClose;
    std::map<std::string, int> mLaunchCount;
};

} // namespace fd
