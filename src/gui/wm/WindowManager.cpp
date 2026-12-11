#include "wm/WindowManager.h"

#include <algorithm>

namespace fd {

WindowId WindowManager::addWindow(std::string const& appId, std::string const& title, float w, float h) {
    Window win;
    win.id = mNextId++;
    win.appId = appId;
    win.title = title;
    win.workspace = mWorkspace;
    win.rect = placeNew(w, h);
    win.restoreRect = win.rect;
    mWindows.push_back(win);
    mStack.push_back(win.id);
    if (mHooks.configure) mHooks.configure(win.id, win.rect.w, win.rect.h);
    setFocused(win.id);
    bump();
    return win.id;
}

void WindowManager::removeWindow(WindowId id) {
    auto it = std::find_if(mWindows.begin(), mWindows.end(), [&](Window const& w) { return w.id == id; });
    if (it == mWindows.end()) return;
    int ws = it->workspace;
    mWindows.erase(it);
    mStack.erase(std::remove(mStack.begin(), mStack.end(), id), mStack.end());
    if (mFocused == id) {
        mFocused = kNoWindow;
        if (ws == mWorkspace) setFocused(topmostOn(mWorkspace));
    }
    bump();
}

void WindowManager::close(WindowId id) {
    if (!find(id)) return;
    if (mHooks.requestClose) mHooks.requestClose(id);
    else removeWindow(id);
}

void WindowManager::focus(WindowId id) {
    Window* w = find(id);
    if (!w) return;
    if (w->workspace != mWorkspace) mWorkspace = w->workspace;
    w->minimized = false;
    raise(id);
    setFocused(id);
    bump();
}

void WindowManager::clearFocus() {
    setFocused(kNoWindow);
    bump();
}

void WindowManager::move(WindowId id, float x, float y) {
    Window* w = find(id);
    if (!w || w->fullscreen) return;
    if (w->maximized) {
        // Dragging a maximized window restores it under the cursor, like most desktops do.
        w->maximized = false;
        w->rect.w = w->restoreRect.w;
        w->rect.h = w->restoreRect.h;
        if (mHooks.configure) mHooks.configure(id, w->rect.w, w->rect.h);
    }
    // keep the title bar reachable: never above the work area, never fully off-screen
    y = std::max(y, mWorkArea.y);
    x = std::clamp(x, mWorkArea.x - w->rect.w + 80.0f, mWorkArea.x + mWorkArea.w - 80.0f);
    y = std::min(y, mWorkArea.y + mWorkArea.h + 40.0f);
    w->rect.x = x;
    w->rect.y = y;
    bump();
}

void WindowManager::resize(WindowId id, Rect r) {
    Window* w = find(id);
    if (!w || w->fullscreen) return;
    r.w = std::max(r.w, w->minW);
    r.h = std::max(r.h, w->minH);
    r.y = std::max(r.y, mWorkArea.y);
    w->maximized = false;
    w->rect = r;
    if (mHooks.configure) mHooks.configure(id, r.w, r.h);
    bump();
}

void WindowManager::adoptSize(WindowId id, float w, float h) {
    Window* win = find(id);
    if (!win || (win->rect.w == w && win->rect.h == h)) return;
    win->rect.w = w;
    win->rect.h = h;
    bump();
}

void WindowManager::setTitle(WindowId id, std::string const& title) {
    if (Window* w = find(id); w && w->title != title) { w->title = title; bump(); }
}

void WindowManager::setAppId(WindowId id, std::string const& appId) {
    if (Window* w = find(id); w && w->appId != appId) { w->appId = appId; bump(); }
}

void WindowManager::setMinimized(WindowId id, bool minimized) {
    Window* w = find(id);
    if (!w || w->minimized == minimized) return;
    w->minimized = minimized;
    if (minimized && mFocused == id) {
        mFocused = kNoWindow;
        setFocused(topmostOn(mWorkspace));
    } else if (!minimized) {
        raise(id);
        setFocused(id);
    }
    bump();
}

void WindowManager::setOutput(Rect output) {
    mOutput = output;
    for (auto& w : mWindows) {
        if (!w.fullscreen || w.rect == output) continue;
        w.rect = output;
        if (mHooks.configure) mHooks.configure(w.id, w.rect.w, w.rect.h);
        bump();
    }
}

void WindowManager::setFullscreen(WindowId id, bool fullscreen) {
    Window* w = find(id);
    if (!w || w->fullscreen == fullscreen) return;
    if (fullscreen) {
        w->fullscreenRestore = w->rect;
        w->rect = mOutput;
    } else {
        w->rect = w->fullscreenRestore;
    }
    w->fullscreen = fullscreen;
    if (mHooks.configure) mHooks.configure(id, w->rect.w, w->rect.h);
    raise(id);
    setFocused(id);
    bump();
}

void WindowManager::toggleFullscreen(WindowId id) {
    if (Window* w = find(id)) setFullscreen(id, !w->fullscreen);
}

void WindowManager::toggleMaximized(WindowId id) {
    Window* w = find(id);
    if (!w) return;
    if (w->fullscreen) setFullscreen(id, false);
    if (!w->maximized) {
        w->restoreRect = w->rect;
        w->rect = mWorkArea;
        w->maximized = true;
    } else {
        w->rect = w->restoreRect;
        w->maximized = false;
    }
    if (mHooks.configure) mHooks.configure(id, w->rect.w, w->rect.h);
    raise(id);
    setFocused(id);
    bump();
}

void WindowManager::switchWorkspace(int ws) {
    ws = std::clamp(ws, 0, kWorkspaceCount - 1);
    if (ws == mWorkspace) return;
    mWorkspace = ws;
    setFocused(topmostOn(ws));
    bump();
}

void WindowManager::moveToWorkspace(WindowId id, int ws) {
    Window* w = find(id);
    if (!w) return;
    w->workspace = std::clamp(ws, 0, kWorkspaceCount - 1);
    if (mFocused == id && w->workspace != mWorkspace) setFocused(topmostOn(mWorkspace));
    bump();
}

void WindowManager::fitToWorkArea() {
    Rect a = mWorkArea;
    for (auto& w : mWindows) {
        if (w.fullscreen) continue;   // follows the output instead (setOutput)
        Rect r = w.maximized ? a : w.rect;
        r.w = std::min(r.w, a.w);
        r.h = std::min(r.h, a.h);
        r.x = std::clamp(r.x, a.x - r.w + 80.0f, a.x + a.w - 80.0f);
        r.y = std::clamp(r.y, a.y, a.y + a.h - 40.0f);
        if (!(r == w.rect)) {
            bool resized = r.w != w.rect.w || r.h != w.rect.h;
            w.rect = r;
            if (resized && mHooks.configure) mHooks.configure(w.id, r.w, r.h);
            bump();
        }
    }
}

Window* WindowManager::find(WindowId id) {
    for (auto& w : mWindows) if (w.id == id) return &w;
    return nullptr;
}
Window const* WindowManager::find(WindowId id) const {
    for (auto& w : mWindows) if (w.id == id) return &w;
    return nullptr;
}

int WindowManager::stackIndex(WindowId id) const {
    auto it = std::find(mStack.begin(), mStack.end(), id);
    return it == mStack.end() ? -1 : int(it - mStack.begin());
}

std::string WindowManager::focusedApp() const {
    auto const* w = find(mFocused);
    return w ? w->appId : std::string{};
}

std::vector<WindowId> WindowManager::windowsOfApp(std::string const& appId) const {
    std::vector<WindowId> out;
    for (WindowId id : mStack) if (find(id)->appId == appId) out.push_back(id);
    return out;
}

int WindowManager::windowCountOn(int ws) const {
    int n = 0;
    for (auto const& w : mWindows) n += (w.workspace == ws);
    return n;
}

WindowId WindowManager::topmostOn(int ws, std::string const* appId) const {
    for (auto it = mStack.rbegin(); it != mStack.rend(); ++it) {
        Window const* w = find(*it);
        if (w->workspace == ws && !w->minimized && (!appId || w->appId == *appId)) return w->id;
    }
    return kNoWindow;
}

Rect WindowManager::placeNew(float w, float h) {
    w = std::min(w, mWorkArea.w - 40.0f);
    h = std::min(h, mWorkArea.h - 40.0f);
    float off = float(mCascade++ % 6) * 28.0f - 70.0f;
    Rect r;
    r.w = w;
    r.h = h;
    r.x = mWorkArea.x + (mWorkArea.w - w) * 0.5f + off;
    r.y = mWorkArea.y + (mWorkArea.h - h) * 0.42f + off;
    r.y = std::max(r.y, mWorkArea.y);
    return r;
}

void WindowManager::raise(WindowId id) {
    mStack.erase(std::remove(mStack.begin(), mStack.end(), id), mStack.end());
    mStack.push_back(id);
}

void WindowManager::setFocused(WindowId id) {
    if (id == mFocused) return;
    if (mFocused != kNoWindow && mHooks.activated) mHooks.activated(mFocused, false);
    mFocused = id;
    if (id != kNoWindow && mHooks.activated) mHooks.activated(id, true);
}

} // namespace fd
