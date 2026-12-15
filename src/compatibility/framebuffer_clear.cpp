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

constexpr GLenum kFramebufferComplete = 0x8CD5;
using PfnCheckNamedFramebufferStatus = GLenum(APIENTRY*)(GLuint, GLenum);

struct ClearDriverApi {
    PfnIsFramebuffer is_framebuffer = nullptr;
    PfnGetIntegerv get_integerv = nullptr;
    PfnBindFramebuffer bind_framebuffer = nullptr;
    PfnClearBufferfv clear_buffer_fv = nullptr;
    PfnClearBufferiv clear_buffer_iv = nullptr;
    PfnClearBufferfi clear_buffer_fi = nullptr;
    PfnCheckNamedFramebufferStatus check_named_framebuffer_status = nullptr;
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
        g_driver.check_named_framebuffer_status = reinterpret_cast<PfnCheckNamedFramebufferStatus>(
            system.resolveProc("glCheckNamedFramebufferStatus"));
        g_driver.ready = g_driver.is_framebuffer && g_driver.get_integerv && g_driver.bind_framebuffer &&
                         g_driver.clear_buffer_fv && g_driver.check_named_framebuffer_status;
        if (!g_driver.ready) {
            std::call_once(g_missing_log_once, []() {
                logLine("framebuffer workaround disabled at runtime: required DSA fallback entry points missing");
            });
        }
    });
    return g_driver;
}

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

enum class ClearOutcome {
    Repaired,
    Disabled,
    UnsupportedBuffer,
    InvalidArgument,
    UnverifiedProfile,
    UnverifiedOperation,
    ZeroTarget,
    InvalidTarget,
    AlreadyBound,
    IncompleteFramebuffer,
    FallbackUnavailable,
    MissingRealEntry,
};

ClearOutcome fromPolicyDecision(ClearGateDecision decision) {
    switch (decision) {
        case ClearGateDecision::Repair: return ClearOutcome::Repaired;
        case ClearGateDecision::Disabled: return ClearOutcome::Disabled;
        case ClearGateDecision::UnsupportedBuffer: return ClearOutcome::UnsupportedBuffer;
        case ClearGateDecision::InvalidArgument: return ClearOutcome::InvalidArgument;
        case ClearGateDecision::UnverifiedProfile: return ClearOutcome::UnverifiedProfile;
        case ClearGateDecision::UnverifiedOperation: return ClearOutcome::UnverifiedOperation;
    }
    return ClearOutcome::Disabled;
}

// Validates target semantics before changing state and never calls glGetError.
// Zero FBO, non-existent/deleted names, incomplete FBOs and already-bound
// targets pass through to the genuine driver so its error/edge behavior is
// preserved exactly.
ClearOutcome executeFallback(const ClearDriverApi& api, ClearOperation operation, GLuint framebuffer,
                             const GLfloat* fv, const GLint* iv, GLfloat fi_depth, GLint fi_stencil) {
    if (!api.ready) return ClearOutcome::FallbackUnavailable;
    if (operation == ClearOperation::Iv && api.clear_buffer_iv == nullptr) {
        return ClearOutcome::FallbackUnavailable;
    }
    if (operation == ClearOperation::Fi && api.clear_buffer_fi == nullptr) {
        return ClearOutcome::FallbackUnavailable;
    }
    if (framebuffer == 0) return ClearOutcome::ZeroTarget;
    if (!api.is_framebuffer(framebuffer)) return ClearOutcome::InvalidTarget;

    GLint previous_draw = 0;
    api.get_integerv(kGlDrawFramebufferBinding, &previous_draw);
    if (static_cast<GLuint>(previous_draw) == framebuffer) {
        // The named clear works when the target is already the draw framebuffer;
        // leave the call to the genuine path to keep its exact semantics.
        return ClearOutcome::AlreadyBound;
    }
    // glIsFramebuffer() just confirmed the name is a live framebuffer object, so
    // querying named status does not add a GL error. Incomplete FBOs pass
    // through so the driver emits its own invalid-framebuffer error.
    if (api.check_named_framebuffer_status(framebuffer, kGlFramebuffer) != kFramebufferComplete) {
        return ClearOutcome::IncompleteFramebuffer;
    }

    api.bind_framebuffer(kGlDrawFramebuffer, framebuffer);
    switch (operation) {
        case ClearOperation::Fv:
            api.clear_buffer_fv(kClearBufferDepth, 0, fv);
            break;
        case ClearOperation::Iv:
            api.clear_buffer_iv(kClearBufferStencil, 0, iv);
            break;
        case ClearOperation::Fi:
            api.clear_buffer_fi(kClearBufferDepthStencil, 0, fi_depth, fi_stencil);
            break;
    }
    api.bind_framebuffer(kGlDrawFramebuffer, static_cast<GLuint>(previous_draw));
    return ClearOutcome::Repaired;
}

void incrementPassThroughReason(ClearOutcome outcome) {
    switch (outcome) {
        case ClearOutcome::Disabled:
            profiler().increment(Counter::FramebufferClearPassThroughDisabled, 1);
            break;
        case ClearOutcome::UnsupportedBuffer:
            profiler().increment(Counter::FramebufferClearPassThroughUnsupportedBuffer, 1);
            break;
        case ClearOutcome::InvalidArgument:
            profiler().increment(Counter::FramebufferClearPassThroughInvalidArgument, 1);
            break;
        case ClearOutcome::UnverifiedProfile:
            profiler().increment(Counter::FramebufferClearPassThroughUnverifiedProfile, 1);
            break;
        case ClearOutcome::UnverifiedOperation:
            profiler().increment(Counter::FramebufferClearPassThroughUnverifiedOperation, 1);
            break;
        case ClearOutcome::ZeroTarget:
            profiler().increment(Counter::FramebufferClearPassThroughZeroTarget, 1);
            break;
        case ClearOutcome::InvalidTarget:
            profiler().increment(Counter::FramebufferClearPassThroughInvalidTarget, 1);
            break;
        case ClearOutcome::AlreadyBound:
            profiler().increment(Counter::FramebufferClearPassThroughAlreadyBound, 1);
            break;
        case ClearOutcome::IncompleteFramebuffer:
            profiler().increment(Counter::FramebufferClearPassThroughIncompleteFramebuffer, 1);
            break;
        case ClearOutcome::FallbackUnavailable:
            profiler().increment(Counter::FramebufferClearPassThroughFallbackUnavailable, 1);
            break;
        case ClearOutcome::MissingRealEntry:
            profiler().increment(Counter::FramebufferClearPassThroughMissingReal, 1);
            break;
        case ClearOutcome::Repaired:
            break;
    }
}

void recordClearCall(ClearOutcome outcome, const Config& config, const FrameTimer& timer) {
    profiler().increment(Counter::FramebufferClearCalls, 1);
    if (outcome == ClearOutcome::Repaired) {
        // framebuffer_clear_wrapped is kept as the legacy name for actual
        // fallback executions; framebuffer_clear_repaired is the explicit key.
        profiler().increment(Counter::FramebufferClearWrapped, 1);
        profiler().increment(Counter::FramebufferClearRepaired, 1);
        if (!config.safe_mode) timer.stop();
        return;
    }
    profiler().increment(Counter::FramebufferClearPassThrough, 1);
    incrementPassThroughReason(outcome);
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
    const FrameTimer timer(config.profiling);
    ClearOutcome outcome = ClearOutcome::MissingRealEntry;
    if (real_fn != nullptr) {
        const HardwareInfo& hardware = currentHardwareInfo();
        const ClearGateDecision gate =
            evaluateClearGate(config, hardware, ClearOperation::Fv, buffer, drawbuffer, value != nullptr);
        if (gate == ClearGateDecision::Repair) {
            outcome = executeFallback(driverApi(), ClearOperation::Fv, framebuffer, value, nullptr, 0.0f, 0);
        } else {
            outcome = fromPolicyDecision(gate);
        }
        if (outcome != ClearOutcome::Repaired) {
            real_fn(framebuffer, buffer, drawbuffer, value);
        }
    }
    recordClearCall(outcome, config, timer);
}

void APIENTRY wrappedClearNamedFramebufferiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             const GLint* value) {
    const Config& config = runtimeConfig();
    const PfnClearNamedFramebufferiv real_fn =
        reinterpret_cast<PfnClearNamedFramebufferiv>(g_real_named_iv.load(std::memory_order_acquire));
    const FrameTimer timer(config.profiling);
    ClearOutcome outcome = ClearOutcome::MissingRealEntry;
    if (real_fn != nullptr) {
        const HardwareInfo& hardware = currentHardwareInfo();
        const ClearGateDecision gate =
            evaluateClearGate(config, hardware, ClearOperation::Iv, buffer, drawbuffer, value != nullptr);
        if (gate == ClearGateDecision::Repair) {
            outcome = executeFallback(driverApi(), ClearOperation::Iv, framebuffer, nullptr, value, 0.0f, 0);
        } else {
            outcome = fromPolicyDecision(gate);
        }
        if (outcome != ClearOutcome::Repaired) {
            real_fn(framebuffer, buffer, drawbuffer, value);
        }
    }
    recordClearCall(outcome, config, timer);
}

void APIENTRY wrappedClearNamedFramebufferfi(GLuint framebuffer, GLenum buffer, GLint drawbuffer,
                                             GLfloat depth, GLint stencil) {
    const Config& config = runtimeConfig();
    const PfnClearNamedFramebufferfi real_fn =
        reinterpret_cast<PfnClearNamedFramebufferfi>(g_real_named_fi.load(std::memory_order_acquire));
    const FrameTimer timer(config.profiling);
    ClearOutcome outcome = ClearOutcome::MissingRealEntry;
    if (real_fn != nullptr) {
        const HardwareInfo& hardware = currentHardwareInfo();
        const ClearGateDecision gate =
            evaluateClearGate(config, hardware, ClearOperation::Fi, buffer, drawbuffer, true);
        if (gate == ClearGateDecision::Repair) {
            outcome = executeFallback(driverApi(), ClearOperation::Fi, framebuffer, nullptr, nullptr, depth, stencil);
        } else {
            outcome = fromPolicyDecision(gate);
        }
        if (outcome != ClearOutcome::Repaired) {
            real_fn(framebuffer, buffer, drawbuffer, depth, stencil);
        }
    }
    recordClearCall(outcome, config, timer);
}

}  // namespace arcgl
