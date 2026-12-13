#include "GpuPlatform.h"
#include "GpuSync.h"
#include <sys/eventfd.h>
#include <cstdlib>

#include <wlr/render/dmabuf.h>
#include <drm_fourcc.h>

#include <cstdio>
#include <cstring>

namespace fd {
namespace {

using GLuint = unsigned;
using GLint = int;
using GLenum = unsigned;
using GLsizei = int;
using GLbitfield = unsigned;
using GLboolean = unsigned char;

constexpr GLenum kFramebuffer = 0x8D40, kRenderbuffer = 0x8D41, kReadFramebuffer = 0x8CA8, kDrawFramebuffer = 0x8CA9,
                 kReadFramebufferBinding = 0x8CAA, kDrawFramebufferBinding = 0x8CA6, kRenderbufferBinding = 0x8CA7,
                 kColorAttachment0 = 0x8CE0, kDepthStencilAttachment = 0x821A, kRGBA8 = 0x8058,
                 kDepth24Stencil8 = 0x88F0, kScissorTest = 0x0C11, kColorBufferBit = 0x4000, kNearest = 0x2600,
                 kFramebufferComplete = 0x8CD5;

template <typename F> void load(F& f, char const* name) { f = reinterpret_cast<F>(eglGetProcAddress(name)); }

} // namespace

struct GpuPlatform::Gl {
    void (*GenFramebuffers)(GLsizei, GLuint*);
    void (*DeleteFramebuffers)(GLsizei, GLuint const*);
    void (*GenRenderbuffers)(GLsizei, GLuint*);
    void (*DeleteRenderbuffers)(GLsizei, GLuint const*);
    void (*BindFramebuffer)(GLenum, GLuint);
    void (*BindRenderbuffer)(GLenum, GLuint);
    void (*RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
    void (*FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
    GLenum (*CheckFramebufferStatus)(GLenum);
    void (*BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
    void (*GetIntegerv)(GLenum, GLint*);
    GLboolean (*IsEnabled)(GLenum);
    void (*Enable)(GLenum);
    void (*Disable)(GLenum);
    void (*Flush)();
    void (*EGLImageTargetRenderbufferStorageOES)(GLenum, void*);

    Gl() {
        load(GenFramebuffers, "glGenFramebuffers");
        load(DeleteFramebuffers, "glDeleteFramebuffers");
        load(GenRenderbuffers, "glGenRenderbuffers");
        load(DeleteRenderbuffers, "glDeleteRenderbuffers");
        load(BindFramebuffer, "glBindFramebuffer");
        load(BindRenderbuffer, "glBindRenderbuffer");
        load(RenderbufferStorage, "glRenderbufferStorage");
        load(FramebufferRenderbuffer, "glFramebufferRenderbuffer");
        load(CheckFramebufferStatus, "glCheckFramebufferStatus");
        load(BlitFramebuffer, "glBlitFramebuffer");
        load(GetIntegerv, "glGetIntegerv");
        load(IsEnabled, "glIsEnabled");
        load(Enable, "glEnable");
        load(Disable, "glDisable");
        load(Flush, "glFlush");
        load(EGLImageTargetRenderbufferStorageOES, "glEGLImageTargetRenderbufferStorageOES");
    }
};

filament::backend::Driver* GpuPlatform::createDriver(void* sharedContext, DriverConfig const& config) {
    // the EGL device behind wlroots' render node: the GPU the outputs and the clients use
    auto queryDevices = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(eglGetProcAddress("eglQueryDevicesEXT"));
    auto queryDeviceString =
        reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC>(eglGetProcAddress("eglQueryDeviceStringEXT"));
    auto getPlatformDisplay =
        reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay display = EGL_NO_DISPLAY;
    if (queryDevices && queryDeviceString && getPlatformDisplay && !mRenderNode.empty()) {
        EGLDeviceEXT devices[16];
        EGLint n = 0;
        if (queryDevices(16, devices, &n)) {
            for (EGLint i = 0; i < n && display == EGL_NO_DISPLAY; ++i) {
                char const* node = queryDeviceString(devices[i], EGL_DRM_RENDER_NODE_FILE_EXT);
                if (node && mRenderNode == node) display = getPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, devices[i], nullptr);
            }
        }
    }
    if (display == EGL_NO_DISPLAY) {
        std::fprintf(stderr, "filament-desktop: no EGL device for %s, using the default display\n", mRenderNode.c_str());
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    }
    EGLint major = 0, minor = 0;
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, &major, &minor)) {
        std::fprintf(stderr, "filament-desktop: eglInitialize failed\n");
        return nullptr;
    }
    setEglDisplay(display);
    return PlatformEGLHeadless::createDriver(sharedContext, config);
}

EGLImageKHR GpuPlatform::importDmabuf(wlr_dmabuf_attributes const& d) {
    static constexpr EGLint kFd[] = { EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE2_FD_EXT,
                                      EGL_DMA_BUF_PLANE3_FD_EXT };
    static constexpr EGLint kOffset[] = { EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT,
                                          EGL_DMA_BUF_PLANE2_OFFSET_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT };
    static constexpr EGLint kPitch[] = { EGL_DMA_BUF_PLANE0_PITCH_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT,
                                         EGL_DMA_BUF_PLANE2_PITCH_EXT, EGL_DMA_BUF_PLANE3_PITCH_EXT };
    static constexpr EGLint kModLo[] = { EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT,
                                         EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT };
    static constexpr EGLint kModHi[] = { EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT,
                                         EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT };
    std::vector<EGLint> a = { EGL_WIDTH, d.width, EGL_HEIGHT, d.height, EGL_LINUX_DRM_FOURCC_EXT, EGLint(d.format) };
    for (int i = 0; i < d.n_planes && i < 4; ++i) {
        a.insert(a.end(), { kFd[i], d.fd[i], kOffset[i], EGLint(d.offset[i]), kPitch[i], EGLint(d.stride[i]) });
        if (d.modifier != DRM_FORMAT_MOD_INVALID)
            a.insert(a.end(), { kModLo[i], EGLint(d.modifier & 0xffffffff), kModHi[i], EGLint(d.modifier >> 32) });
    }
    a.insert(a.end(), { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE });
    static auto create = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
    EGLImageKHR img = create ? create(getEglDisplay(), EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a.data())
                             : EGL_NO_IMAGE_KHR;
    if (img == EGL_NO_IMAGE_KHR) std::fprintf(stderr, "filament-desktop: dmabuf import failed (0x%x)\n", eglGetError());
    return img;
}

void GpuPlatform::destroyImage(EGLImageKHR image) {
    if (image == EGL_NO_IMAGE_KHR) return;
    {
        // its framebuffer (if it was a target) goes on the driver thread, before the image
        std::lock_guard<std::mutex> lock(mLock);
        mDeadImages.push_back(image);
    }
}

void GpuPlatform::setTarget(EGLImageKHR image, int width, int height) {
    std::lock_guard<std::mutex> lock(mLock);
    mTarget = image;
    mWidth = width;
    mHeight = height;
    mWritten = false;
}

bool GpuPlatform::targetWritten() {
    std::lock_guard<std::mutex> lock(mLock);
    return mWritten;
}

void GpuPlatform::ensureFrameStorage() {
    int w, h;
    {
        std::lock_guard<std::mutex> lock(mLock);
        w = mWidth;
        h = mHeight;
    }
    if (w <= 0 || h <= 0 || (w == mAllocW && h == mAllocH)) return;
    GLint prevRb = 0;
    mGl->GetIntegerv(kRenderbufferBinding, &prevRb);
    mGl->BindRenderbuffer(kRenderbuffer, mColorRb);
    mGl->RenderbufferStorage(kRenderbuffer, kRGBA8, w, h);
    mGl->BindRenderbuffer(kRenderbuffer, mDepthRb);
    mGl->RenderbufferStorage(kRenderbuffer, kDepth24Stencil8, w, h);
    mGl->BindRenderbuffer(kRenderbuffer, GLuint(prevRb));
    mAllocW = w;
    mAllocH = h;
}

uint32_t GpuPlatform::getDefaultFramebufferObject() noexcept {
    // called once by Filament (it keeps the name): the storage behind it follows the frame size
    if (!mGl) mGl = new Gl();
    if (!mFbo) {
        if (getenv("FD_PERF")) {
            auto str = reinterpret_cast<const unsigned char* (*)(unsigned)>(eglGetProcAddress("glGetString"));
            if (str) {
                std::printf("Filament: %s, %s, %s\n", str(0x1F01), str(0x1F02), str(0x8B8C));
                auto precision = reinterpret_cast<void (*)(unsigned, unsigned, int*, int*)>(
                    eglGetProcAddress("glGetShaderPrecisionFormat"));
                if (precision && std::strstr(reinterpret_cast<const char*>(str(0x1F02)), "OpenGL ES")) {
                    int range[2]{}, medium = 0, high = 0;
                    precision(0x8B30, 0x8DF1, range, &medium);
                    precision(0x8B30, 0x8DF2, range, &high);
                    std::printf("fragment precision: mediump %d bits, highp %d bits\n", medium, high);
                }
            }
        }
        GLint prevFb = 0, prevRb = 0;
        mGl->GetIntegerv(kDrawFramebufferBinding, &prevFb);
        mGl->GetIntegerv(kRenderbufferBinding, &prevRb);
        mGl->GenRenderbuffers(1, &mColorRb);
        mGl->GenRenderbuffers(1, &mDepthRb);
        ensureFrameStorage();
        mGl->GenFramebuffers(1, &mFbo);
        mGl->BindFramebuffer(kFramebuffer, mFbo);
        mGl->FramebufferRenderbuffer(kFramebuffer, kColorAttachment0, kRenderbuffer, mColorRb);
        mGl->FramebufferRenderbuffer(kFramebuffer, kDepthStencilAttachment, kRenderbuffer, mDepthRb);
        if (mGl->CheckFramebufferStatus(kFramebuffer) != kFramebufferComplete)
            std::fprintf(stderr, "filament-desktop: frame buffer incomplete\n");
        mGl->BindFramebuffer(kFramebuffer, GLuint(prevFb));
        mGl->BindRenderbuffer(kRenderbuffer, GLuint(prevRb));
    }
    return mFbo;
}

GpuPlatform::~GpuPlatform() {
    if (mClientFence >= 0) close(mClientFence);
    if (mFence >= 0) close(mFence);
    delete mGl;
}

void GpuPlatform::setClientFence(int fd) {
    // If beginFrame skipped, a later fence on the same producer covers both batches.
    int prior = mClientFence.exchange(fd);
    if (prior >= 0) close(prior);
}

void GpuPlatform::beginFrame(int64_t clock, int64_t interval, uint32_t id) noexcept {
    PlatformEGLHeadless::beginFrame(clock, interval, id);
    int fence = mClientFence.exchange(-1);
    if (fence >= 0) importGpuFence(fence);
}

void GpuPlatform::commit(SwapChain* swapChain) noexcept {
    if (!mGl) mGl = new Gl();
    EGLImageKHR target;
    int w, h;
    std::vector<EGLImageKHR> dead;
    {
        std::lock_guard<std::mutex> lock(mLock);
        target = mTarget;
        w = mWidth;
        h = mHeight;
        dead.swap(mDeadImages);
    }
    GLint prevRead = 0, prevDraw = 0, prevRb = 0;
    mGl->GetIntegerv(kReadFramebufferBinding, &prevRead);
    mGl->GetIntegerv(kDrawFramebufferBinding, &prevDraw);
    mGl->GetIntegerv(kRenderbufferBinding, &prevRb);

    static auto destroy = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
    for (EGLImageKHR img : dead) {
        auto it = mTargets.find(img);
        if (it != mTargets.end()) {
            mGl->DeleteFramebuffers(1, &it->second.fbo);
            mGl->DeleteRenderbuffers(1, &it->second.rb);
            mTargets.erase(it);
        }
        if (destroy) destroy(getEglDisplay(), img);
    }

    bool written = false;
    if (mFbo && target != EGL_NO_IMAGE_KHR && w == mAllocW && h == mAllocH) {
        TargetFbo& t = mTargets[target];
        if (!t.fbo) {
            mGl->GenRenderbuffers(1, &t.rb);
            mGl->BindRenderbuffer(kRenderbuffer, t.rb);
            mGl->EGLImageTargetRenderbufferStorageOES(kRenderbuffer, target);
            mGl->GenFramebuffers(1, &t.fbo);
            mGl->BindFramebuffer(kFramebuffer, t.fbo);
            mGl->FramebufferRenderbuffer(kFramebuffer, kColorAttachment0, kRenderbuffer, t.rb);
            if (mGl->CheckFramebufferStatus(kFramebuffer) != kFramebufferComplete)
                std::fprintf(stderr, "filament-desktop: output buffer not renderable\n");
        }
        bool scissor = mGl->IsEnabled(kScissorTest);
        if (scissor) mGl->Disable(kScissorTest);
        mGl->BindFramebuffer(kReadFramebuffer, mFbo);
        mGl->BindFramebuffer(kDrawFramebuffer, t.fbo);
        mGl->BlitFramebuffer(0, 0, w, h, 0, h, w, 0, kColorBufferBit, kNearest);   // bottom-up -> top-down
        if (scissor) mGl->Enable(kScissorTest);
        if (mCompletion >= 0) {
            int fence = exportGpuFence();
            mFence = fence;
            if (!mLoggedSync && getenv("FD_PERF")) {
                std::printf("output sync: %s\n", fence >= 0 ? "native fence" : "driver thread wait");
                mLoggedSync = true;
            }
            if (fence < 0) {
                static auto finish = reinterpret_cast<void (*)()>(eglGetProcAddress("glFinish"));
                finish();
            }
        } else mGl->Flush();
        written = true;
    }
    mGl->BindFramebuffer(kReadFramebuffer, GLuint(prevRead));
    mGl->BindFramebuffer(kDrawFramebuffer, GLuint(prevDraw));
    mGl->BindRenderbuffer(kRenderbuffer, GLuint(prevRb));
    ensureFrameStorage();   // a new size: the next frame renders at it

    {
        std::lock_guard<std::mutex> lock(mLock);
        if (target == mTarget) mWritten = written;
    }
    PlatformEGLHeadless::commit(swapChain);
    if (mCompletion >= 0) {
        while (eventfd_write(mCompletion, 1) < 0 && errno == EINTR) {}
    }
}

} // namespace fd
