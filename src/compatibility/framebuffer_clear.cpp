#include "compatibility/framebuffer_clear.h"

#include <windows.h>

#include <atomic>
#include <mutex>

#include "core/config.h"
#include "core/logger.h"
#include "core/runtime.h"
#include "hardware/hardware.h"
#include "loader/system_opengl.h"
#include "profiling/profiler.h"

namespace arcgl {
namespace {

struct ClearDriverApi {
    PfnIsFramebuffer is_framebuffer = nullptr;
    PfnGetIntegerv get_integerv = nullptr;
    PfnBindFramebuffer bind_framebuffer = nullptr;
    PfnClearBufferfv clear_buffer_fv = nullptr;
    PfnClearBufferiv clear_buffer_iv = nullptr;
    PfnClearBufferfi clear_buffer_fi = nullptr;
    bool ready = false;
    std::once_flag once;
};

ClearDriverApi g_driver;
std::atomic<void*> g_real_named_fv{nullptr};
std::atomic<void*> g_real_named_iv{nullptr};
std::atomic<void*> g_real_named_fi{nullptr};
std::once_flag g_missing_log_once;

const ClearDriverApi& driverApi() {
    std::call_once(g_driver.once, []() {
        SystemOpenGL& system = systemOpenGL();
        if (!system.ensureLoaded()) {
            logLine("framebuffer workaround disabled at runtime: genuine opengl32.dll unavailable");
            return;
        }
        g_driver.is_framebuffer = reinterpret_cast<PfnIsFramebuffer>(system.resolveProc("glIsFramebuffer"));
        g_driver.get_integerv = reinterpret_cast<PfnGetIntegerv>(system.resolveProc("glGetIntegerv"));
        g_driver.bind_framebuffer = reinterpret_cast<PfnBindFramebuffer>(system.resolveProc("glBindFramebuffer"));
        g_driver.clear_buffer_fv = reinterpret_cast<PfnClearBufferfv>(system.resolveProc("glClearBufferfv"));
        g_driver.clear_buffer_iv = reinterpret_cast<PfnClearBufferiv>(system.resolveProc("glClearBufferiv"));
        g_driver.clear_buffer_fi = reinterpret_cast<PfnClearBufferfi>(system.resolveProc("glClearBufferfi"));
        g_driver.ready = g_driver.is_framebuffer && g_driver.get_integerv && g_driver.bind_framebuffer &&
                         g_driver.clear_buffer_fv;
        if (!g_driver.ready) {
            std::call_once(g_missing_log_once, []() {
                logLine("framebuffer workaround disabled at runtime: required DSA fallback entry points missing");
            });
        }
    });
    return g_driver;
}

enum class ClearKind { Fv, Iv, Fi };

struct FrameTimer {
    bool enabled = false;
    LARGE_INTEGER start{};
    explicit FrameTimer(bool on) : enabled(on) {
        if (enabled) QueryPerformanceCounter(&start);
    }
    void stop() const {
        if (!enabled) return;
        LARGE_INTEGER end{};
        LARGE_INTEGER freq{};
        QueryPerformanceCounter(&end);
        QueryPerformanceFrequency(&freq);
        const auto elapsed = static_cast<std::uint64_t>(end.QuadPart - start.QuadPart);
        const auto ns = freq.QuadPart > 0 ? (elapsed * 1000000000ULL) / static_cast<std::uint64_t>(freq.QuadPart) : 0;
        profiler().addNanoseconds(Counter::FramebufferWorkaroundNs, ns);
    }
};

// Returns true when the non-DSA fallback was executed. All validation is done
// before changing any state, and existing GL errors are never consumed.
bool tryBindClearRestore(const ClearDriverApi& api, GLuint framebuffer, bool use_fi, bool use_iv,
                         GLenum clear_buffer, GLint drawbuffer, const GLfloat* fv, const GLint* iv,
                         GLfloat fi_depth, GLint fi_stencil) {
    if (!api.ready || framebuffer == 0) return false;
    if (!api.is_framebuffer(framebuffer)) return false;

    GLint previous_draw = 0;
    api.get_integerv(kGlDrawFramebufferBinding, &previous_draw);
    if (static_cast<GLuint>(previous_draw) == framebuffer) {
        // The named clear works when the target is already the draw framebuffer;
        // leave the call to the genuine path to keep its exact semantics.
        return false;
    }

    const bool need_fi = use_fi && api.clear_buffer_fi != nullptr;
    const bool need_iv = use_iv && api.clear_buffer_iv != nullptr;
    if ((use_fi && !need_fi) || (use_iv && !need_iv)) return false;

    api.bind_framebuffer(kGlDrawFramebuffer, framebuffer);
    if (use_fi) {
        api.clear_buffer_fi(kGlDepthStencil, drawbuffer, fi_depth, fi_stencil);
    } else if (use_iv) {
        api.clear_buffer_iv(clear_buffer, drawbuffer, iv);
    } else {
        api.clear_buffer_fv(clear_buffer, drawbuffer, fv);
    }
    api.bind_framebuffer(kGlDrawFramebuffer, static_cast<GLuint>(previous_draw));
    return true;
}

void finishClearCall(Counter call_counter, bool wrapped, const Config& config, const FrameTimer& timer) {
    profiler().increment(call_counter, 1);
    if (wrapped) {
        profiler().increment(Counter::FramebufferClearWrapped, 1);
    } else {
        profiler().increment(Counter::FramebufferClearPassThrough, 1);
    }
    if (wrapped && !config.safe_mode) {
        timer.stop();
    }
}

}  // namespace

void registerRealClearNamedFv(void* proc) {
    g_real_named_fv.store(proc, std::memory_order_release);
}
void registerRealClearNamedIv(void* proc) {
    g_real_named_iv.store(proc, std::memory_order_release);
}
void registerRealClearNamedFi(void* proc) {
    g_real_named_fi.store(proc, std::memory_order_release);
}

void APIENTRY wrappedClearNamedFramebufferfv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLfloat* value) {
    const Config& config = runtimeConfig();
    const PfnClearNamedFramebufferfv real_fn =
        reinterpret_cast<PfnClearNamedFramebufferfv>(g_real_named_fv.load(std::memory_order_acquire));
    if (real_fn == nullptr) {
        return;
    }
    const FrameTimer timer(config.profiling);
    bool wrapped = false;
    const HardwareInfo& hardware = currentHardwareInfo();
    if (value != nullptr &&
        clearWorkaroundGatedForBuffer(config, hardware, buffer, kGlDepth)) {
        wrapped = tryBindClearRestore(driverApi(), framebuffer, false, false, kGlDepth, drawbuffer, value, nullptr,
                                      0.0f, 0);
    }
    if (!wrapped) {
        real_fn(framebuffer, buffer, drawbuffer, value);
    }
    finishClearCall(Counter::FramebufferClearCalls, wrapped, config, timer);
}

void APIENTRY wrappedClearNamedFramebufferiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLint* value) {
    const Config& config = runtimeConfig();
    const PfnClearNamedFramebufferiv real_fn =
        reinterpret_cast<PfnClearNamedFramebufferiv>(g_real_named_iv.load(std::memory_order_acquire));
    if (real_fn == nullptr) {
        return;
    }
    const FrameTimer timer(config.profiling);
    bool wrapped = false;
    const HardwareInfo& hardware = currentHardwareInfo();
    if (value != nullptr && clearWorkaroundGatedForBuffer(config, hardware, buffer, kGlStencil)) {
        wrapped = tryBindClearRestore(driverApi(), framebuffer, false, true, kGlStencil, drawbuffer, nullptr,
                                      value, 0.0f, 0);
    }
    if (!wrapped) {
        real_fn(framebuffer, buffer, drawbuffer, value);
    }
    finishClearCall(Counter::FramebufferClearCalls, wrapped, config, timer);
}

void APIENTRY wrappedClearNamedFramebufferfi(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             GLfloat depth, GLint stencil) {
    const Config& config = runtimeConfig();
    const PfnClearNamedFramebufferfi real_fn =
        reinterpret_cast<PfnClearNamedFramebufferfi>(g_real_named_fi.load(std::memory_order_acquire));
    if (real_fn == nullptr) {
        return;
    }
    const FrameTimer timer(config.profiling);
    bool wrapped = false;
    const HardwareInfo& hardware = currentHardwareInfo();
    if (clearWorkaroundGatedForBuffer(config, hardware, buffer, kGlDepthStencil)) {
        wrapped = tryBindClearRestore(driverApi(), framebuffer, true, false, kGlDepthStencil, drawbuffer,
                                      nullptr, nullptr, depth, stencil);
    }
    if (!wrapped) {
        real_fn(framebuffer, buffer, drawbuffer, depth, stencil);
    }
    finishClearCall(Counter::FramebufferClearCalls, wrapped, config, timer);
}

}  // namespace arcgl
