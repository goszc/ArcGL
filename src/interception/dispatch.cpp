#include "interception/dispatch.h"

#include <cstring>

#include "compatibility/framebuffer_clear.h"
#include "core/config.h"
#include "core/logger.h"
#include "core/runtime.h"
#include "draw/indirect.h"
#include "loader/system_opengl.h"
#include "profiling/profiler.h"

namespace arcgl {
namespace {

bool equalName(LPCSTR name, const char* expected) {
    return name != nullptr && std::strcmp(name, expected) == 0;
}

void logOnce(const char* message) {
    // Dispatch log is intentionally low-volume: only proof of wrapper selection
    // and loader failures are recorded, never per-call events.
    static const char* last_message = nullptr;
    if (last_message != message) {
        last_message = message;
        logLine(message);
    }
}

}  // namespace

PROC proxyWglGetProcAddress(LPCSTR name) {
    if (name == nullptr || name[0] == '\0') return nullptr;
    const Config& config = runtimeConfig();
    profiler().increment(Counter::WglGetProcAddressCalls, 1);

    SystemOpenGL& system = systemOpenGL();
    if (!system.ensureLoaded()) {
        return nullptr;
    }

    PROC real = system.resolveProc(name);
    if (isInvalidProc(real)) {
        profiler().increment(Counter::WglGetProcAddressFallback, 1);
        return nullptr;
    }
    if (config.safe_mode) {
        return real;
    }

    if (equalName(name, "glClearNamedFramebufferfv")) {
        if (config.framebuffer_clear_workaround == TriState::Off) return real;
        registerRealClearNamedFv(reinterpret_cast<void*>(real));
        profiler().increment(Counter::WglGetProcAddressWrapped, 1);
        logOnce("dispatch: glClearNamedFramebufferfv wrapper available (hardware-gated at call time)");
        return reinterpret_cast<PROC>(&wrappedClearNamedFramebufferfv);
    }
    if (equalName(name, "glClearNamedFramebufferiv")) {
        if (config.framebuffer_clear_workaround == TriState::Off) return real;
        registerRealClearNamedIv(reinterpret_cast<void*>(real));
        profiler().increment(Counter::WglGetProcAddressWrapped, 1);
        return reinterpret_cast<PROC>(&wrappedClearNamedFramebufferiv);
    }
    if (equalName(name, "glClearNamedFramebufferfi")) {
        if (config.framebuffer_clear_workaround == TriState::Off) return real;
        registerRealClearNamedFi(reinterpret_cast<void*>(real));
        profiler().increment(Counter::WglGetProcAddressWrapped, 1);
        return reinterpret_cast<PROC>(&wrappedClearNamedFramebufferfi);
    }
    if (equalName(name, "glMultiDrawElementsIndirectCountARB")) {
        if (!config.profiling && !config.indirect_draw_workaround) return real;
        registerRealMultiDrawCountArb(reinterpret_cast<void*>(real));
        profiler().increment(Counter::WglGetProcAddressWrapped, 1);
        return reinterpret_cast<PROC>(&wrappedMultiDrawElementsIndirectCountArb);
    }
    if (equalName(name, "glMultiDrawElementsIndirectCount")) {
        if (!config.profiling && !config.indirect_draw_workaround) return real;
        registerRealMultiDrawCountCore(reinterpret_cast<void*>(real));
        profiler().increment(Counter::WglGetProcAddressWrapped, 1);
        return reinterpret_cast<PROC>(&wrappedMultiDrawElementsIndirectCountCore);
    }
    if (equalName(name, "glMultiDrawElementsIndirect")) {
        registerRealMultiDrawIndirect(reinterpret_cast<void*>(real));
        return real;
    }
    return real;
}

PROC proxyWglGetDefaultProcAddress(LPCSTR name) {
    if (name == nullptr || name[0] == '\0') return nullptr;
    SystemOpenGL& system = systemOpenGL();
    if (!system.ensureLoaded()) return nullptr;
    PROC proc = system.callRealWglGetDefaultProcAddress(name);
    if (!isInvalidProc(proc)) return proc;
    proc = system.getExport(name);
    return isInvalidProc(proc) ? nullptr : proc;
}

}  // namespace arcgl
