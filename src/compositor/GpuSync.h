#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <unistd.h>

namespace fd {

// EGL displays can differ even on the same GPU. Pass a Linux sync_file between
// them, never an EGLSync handle. Call with the producer's context current.
inline int exportGpuFence() {
    EGLDisplay d = eglGetCurrentDisplay();
    const char* extensions = eglQueryString(d, EGL_EXTENSIONS);
    if (!extensions || !std::strstr(extensions, "EGL_ANDROID_native_fence_sync")) return -1;
    static auto create = reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(eglGetProcAddress("eglCreateSyncKHR"));
    static auto destroy = reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(eglGetProcAddress("eglDestroySyncKHR"));
    static auto duplicate = reinterpret_cast<PFNEGLDUPNATIVEFENCEFDANDROIDPROC>(eglGetProcAddress("eglDupNativeFenceFDANDROID"));
    static auto flush = reinterpret_cast<void (*)()>(eglGetProcAddress("glFlush"));
    if (!create || !destroy || !duplicate || !flush) return -1;
    EGLSyncKHR sync = create(d, EGL_SYNC_NATIVE_FENCE_ANDROID, nullptr);
    if (sync == EGL_NO_SYNC_KHR) return -1;
    flush();
    int fence = duplicate(d, sync);
    destroy(d, sync);
    return fence;
}

inline void waitGpuFence(int fence) {
    pollfd p{ fence, POLLIN, 0 };
    while (poll(&p, 1, -1) < 0 && errno == EINTR) {}
    close(fence);
}

// Queue a GPU-side dependency in the consumer context. Keep the original
// descriptor until import and wait both succeed so we can fall back to poll.
inline void importGpuFence(int fence) {
    EGLDisplay d = eglGetCurrentDisplay();
    static auto create = reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(eglGetProcAddress("eglCreateSyncKHR"));
    static auto destroy = reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(eglGetProcAddress("eglDestroySyncKHR"));
    static auto wait = reinterpret_cast<PFNEGLWAITSYNCKHRPROC>(eglGetProcAddress("eglWaitSyncKHR"));
    const char* extensions = eglQueryString(d, EGL_EXTENSIONS);
    if (create && destroy && wait && extensions && std::strstr(extensions, "EGL_ANDROID_native_fence_sync") &&
        std::strstr(extensions, "EGL_KHR_wait_sync")) {
        int copy = dup(fence);
        if (copy >= 0) {
            EGLint attrs[] = { EGL_SYNC_NATIVE_FENCE_FD_ANDROID, copy, EGL_NONE };
            EGLSyncKHR sync = create(d, EGL_SYNC_NATIVE_FENCE_ANDROID, attrs);
            if (sync != EGL_NO_SYNC_KHR) {
                bool queued = wait(d, sync, 0) == EGL_TRUE;
                destroy(d, sync);
                if (queued) {
                    close(fence);
                    return;
                }
            } else close(copy);
        }
    }
    waitGpuFence(fence);
}

} // namespace fd
