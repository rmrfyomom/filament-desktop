#pragma once

#include <backend/platforms/PlatformEGLHeadless.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct wlr_dmabuf_attributes;

namespace fd {

// Filament's OpenGL platform for the compositor on a GPU: no pixels go through the CPU.
//  - Filament runs on the same GPU as wlroots (the EGL device of wlroots' render node);
//  - it draws each frame into an off-screen framebuffer of its own, which commit() copies
//    (flipped: GL is bottom-up, scanout is top-down) into the output buffer wlroots will put
//    on screen, set with setTarget() before the frame;
//  - window contents arrive as dmabufs (wlroots composites each window's surfaces into one),
//    imported as EGL images that Filament samples as external textures.
// Shaders compile on the driver thread: a second, shared GL context on a compiler thread
// crashes Mesa's threaded GL (detach_shader on the compiler thread).
class GpuPlatform final : public filament::backend::PlatformEGLHeadless {
public:
    explicit GpuPlatform(std::string renderNode) : mRenderNode(std::move(renderNode)) {}

    // ---- the compositor's side (main thread)
    EGLImageKHR importDmabuf(wlr_dmabuf_attributes const& dmabuf);
    void destroyImage(EGLImageKHR image);   // after Filament stopped drawing with / into it
    // the output buffer the next frame lands in, and the frame's size
    void setTarget(EGLImageKHR image, int width, int height);
    // true once the frame since the last setTarget() has been copied into its target
    bool targetWritten();
    void setCompletionFd(int fd) { mCompletion = fd; }
    int takeFence() { return mFence.exchange(-1); }
    void setClientFence(int fd);
    ~GpuPlatform() override;
    void beginFrame(int64_t clock, int64_t interval, uint32_t id) noexcept override;

    // ---- Filament's side (driver thread)
    filament::backend::Driver* createDriver(void* sharedContext, DriverConfig const& config) override;
    bool isExtraContextSupported() const noexcept override { return false; }
    uint32_t getDefaultFramebufferObject() noexcept override;
    void commit(SwapChain* swapChain) noexcept override;

private:
    struct Gl;
    struct TargetFbo { unsigned rb = 0, fbo = 0; };
    void ensureFrameStorage();

    bool mLoggedSync = false;
    int mCompletion = -1;
    std::atomic<int> mFence{-1}, mClientFence{-1};
    std::string mRenderNode;
    Gl* mGl = nullptr;   // GL entry points, loaded on the driver thread

    // Filament's default framebuffer: colour + depth/stencil, the frame's size
    unsigned mFbo = 0, mColorRb = 0, mDepthRb = 0;
    int mAllocW = 0, mAllocH = 0;

    std::mutex mLock;   // guards the fields below (main thread <-> driver thread)
    EGLImageKHR mTarget = EGL_NO_IMAGE_KHR;
    int mWidth = 0, mHeight = 0;
    bool mWritten = false;
    std::unordered_map<EGLImageKHR, TargetFbo> mTargets;   // driver thread only
    std::vector<EGLImageKHR> mDeadImages;                  // GL objects to drop on the driver thread
};

} // namespace fd
