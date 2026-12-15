#include "compatibility/framebuffer_clear.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>

#include "compatibility/clear_policy.h"
#include "core/config.h"
#include "core/logger.h"
#include "core/runtime.h"
#include "interception/context_dispatch.h"
#include "profiling/profiler.h"

namespace arcgl {
namespace {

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

void logMissingDriverOnce() {
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true, std::memory_order_acq_rel)) {
        logLine("framebuffer workaround disabled at runtime: required DSA fallback entry points missing");
    }
}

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

void countUnresolvedCall() {
    profiler().increment(Counter::ContextDispatchUnresolvedCalls, 1);
}

}  // namespace

void APIENTRY wrappedClearNamedFramebufferfv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLfloat* value) {
    const Config& config = runtimeConfig();
    // Adapter API: resolve the genuine driver pointer only for the currently
    // active context. Never fall back to a pointer retained from another
    // context or to a null call.
    const auto table = acquireCurrentDispatchTable();
    if (!table || table->clear_named_fv == nullptr) {
        countUnresolvedCall();
        return;
    }
    const auto real_fn = reinterpret_cast<PfnClearNamedFramebufferfv>(table->clear_named_fv);
    const FrameTimer timer(config.profiling);
    bool wrapped = false;
    const HardwareInfo& hardware = table->hardware;
    if (value != nullptr &&
        clearWorkaroundGatedForBuffer(config, hardware, buffer, kGlDepth)) {
        if (!table->clear_driver.ready) logMissingDriverOnce();
        wrapped = tryBindClearRestore(table->clear_driver, framebuffer, false, false, kGlDepth, drawbuffer, value,
                                      nullptr, 0.0f, 0);
    }
    if (!wrapped) {
        real_fn(framebuffer, buffer, drawbuffer, value);
    }
    finishClearCall(Counter::FramebufferClearCalls, wrapped, config, timer);
}

void APIENTRY wrappedClearNamedFramebufferiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLint* value) {
    const Config& config = runtimeConfig();
    const auto table = acquireCurrentDispatchTable();
    if (!table || table->clear_named_iv == nullptr) {
        countUnresolvedCall();
        return;
    }
    const auto real_fn = reinterpret_cast<PfnClearNamedFramebufferiv>(table->clear_named_iv);
    const FrameTimer timer(config.profiling);
    bool wrapped = false;
    const HardwareInfo& hardware = table->hardware;
    if (value != nullptr && clearWorkaroundGatedForBuffer(config, hardware, buffer, kGlStencil)) {
        if (!table->clear_driver.ready) logMissingDriverOnce();
        wrapped = tryBindClearRestore(table->clear_driver, framebuffer, false, true, kGlStencil, drawbuffer, nullptr,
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
    const auto table = acquireCurrentDispatchTable();
    if (!table || table->clear_named_fi == nullptr) {
        countUnresolvedCall();
        return;
    }
    const auto real_fn = reinterpret_cast<PfnClearNamedFramebufferfi>(table->clear_named_fi);
    const FrameTimer timer(config.profiling);
    bool wrapped = false;
    const HardwareInfo& hardware = table->hardware;
    if (clearWorkaroundGatedForBuffer(config, hardware, buffer, kGlDepthStencil)) {
        if (!table->clear_driver.ready) logMissingDriverOnce();
        wrapped = tryBindClearRestore(table->clear_driver, framebuffer, true, false, kGlDepthStencil, drawbuffer,
                                      nullptr, nullptr, depth, stencil);
    }
    if (!wrapped) {
        real_fn(framebuffer, buffer, drawbuffer, depth, stencil);
    }
    finishClearCall(Counter::FramebufferClearCalls, wrapped, config, timer);
}

}  // namespace arcgl
