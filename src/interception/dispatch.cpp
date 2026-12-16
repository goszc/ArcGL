#include "interception/dispatch.h"

#include <atomic>
#include <cstdint>

#include "compatibility/framebuffer_clear.h"
#include "core/config.h"
#include "core/gl_types.h"
#include "core/logger.h"
#include "core/runtime.h"
#include "draw/indirect.h"
#include "shaders/visibility.h"
#include "interception/context_dispatch.h"
#include "interception/dispatch_policy.h"
#include "loader/system_opengl.h"
#include "profiling/profiler.h"

namespace arcgl {
namespace {

enum LogEvent : std::uint32_t {
    kLogWrapperAvailable = 1u << 0,
    kLogWrappedCallWithoutTarget = 1u << 1,
};

// Thread-safe "once per event" logging. Dispatch logging is intentionally
// low-volume; never called per successful call.
void logOnce(LogEvent event, const char* message) {
    static std::atomic<std::uint32_t> emitted{0};
    const std::uint32_t bit = static_cast<std::uint32_t>(event);
    if ((emitted.load(std::memory_order_relaxed) & bit) != 0) return;
    if ((emitted.fetch_or(bit, std::memory_order_acq_rel) & bit) == 0) {
        logLine(message);
    }
}

HGLRC getSystemCurrentContext() {
    return systemOpenGL().currentContext();
}

PROC resolveSystemProc(const char* name) {
    SystemOpenGL& system = systemOpenGL();
    if (!system.ensureLoaded()) return nullptr;
    return system.resolveProc(name);
}

ContextDispatchEnvironment productionEnvironment() {
    ContextDispatchEnvironment environment;
    environment.get_current_context = &getSystemCurrentContext;
    environment.resolve_proc = &resolveSystemProc;
    return environment;
}

const DispatchWrappers& wrapperTable() {
    static const DispatchWrappers wrappers = []() {
        DispatchWrappers table;
        table.shader_source = reinterpret_cast<PROC>(&wrappedShaderSource);
        table.clear_named_framebuffer_fv = reinterpret_cast<PROC>(&wrappedClearNamedFramebufferfv);
        table.clear_named_framebuffer_iv = reinterpret_cast<PROC>(&wrappedClearNamedFramebufferiv);
        table.clear_named_framebuffer_fi = reinterpret_cast<PROC>(&wrappedClearNamedFramebufferfi);
        table.multi_draw_count_arb = reinterpret_cast<PROC>(&wrappedMultiDrawElementsIndirectCountArb);
        table.multi_draw_count_core = reinterpret_cast<PROC>(&wrappedMultiDrawElementsIndirectCountCore);
        table.wgl_create_context = reinterpret_cast<PROC>(&proxyWglCreateContext);
        table.wgl_delete_context = reinterpret_cast<PROC>(&proxyWglDeleteContext);
        table.wgl_make_current = reinterpret_cast<PROC>(&proxyWglMakeCurrent);
        table.wgl_create_context_attribs_arb = reinterpret_cast<PROC>(&proxyWglCreateContextAttribsArb);
        table.wgl_make_context_current_arb = reinterpret_cast<PROC>(&proxyWglMakeContextCurrentArb);
        table.wgl_make_context_current_ext = reinterpret_cast<PROC>(&proxyWglMakeContextCurrentExt);
        return table;
    }();
    return wrappers;
}

bool takeRealTarget(const std::shared_ptr<const ContextDispatchTable>& table, void* entry,
                    void** out) {
    if (!table) {
        logOnce(kLogWrappedCallWithoutTarget,
                "dispatch: wrapped call without current context skipped (no genuine target)");
        profiler().increment(Counter::ContextDispatchUnresolvedCalls, 1);
        return false;
    }
    if (entry == nullptr) {
        logOnce(kLogWrappedCallWithoutTarget,
                "dispatch: wrapped call not supported by current context skipped (no genuine target)");
        profiler().increment(Counter::ContextDispatchUnresolvedCalls, 1);
        return false;
    }
    *out = entry;
    return true;
}

}  // namespace

ContextDispatchManager& contextDispatch() {
    // Intentionally leaked function-local singleton: avoids static destruction
    // order hazards with atexit profiler flushing in a DLL.
    static ContextDispatchManager* manager = new ContextDispatchManager(productionEnvironment());
    return *manager;
}

std::shared_ptr<const ContextDispatchTable> acquireCurrentDispatchTable() {
    return contextDispatch().acquireCurrentTable();
}

PROC proxyWglGetProcAddress(LPCSTR name) {
    if (name == nullptr || name[0] == '\0') return nullptr;
    const Config& config = runtimeConfig();
    profiler().increment(Counter::WglGetProcAddressCalls, 1);

    SystemOpenGL& system = systemOpenGL();
    if (!system.ensureLoaded()) {
        return nullptr;
    }

    const PROC real = system.resolveProc(name);
    if (isInvalidProc(real)) {
        profiler().increment(Counter::WglGetProcAddressFallback, 1);
        return nullptr;
    }

    const DispatchSelection selection = selectDispatchProc(name, real, config, wrapperTable());
    if (selection.proc == nullptr) {
        return nullptr;
    }
    if (selection.wrapped) {
        profiler().increment(Counter::WglGetProcAddressWrapped, 1);
        logOnce(kLogWrapperAvailable,
                "dispatch: context-aware wrappers selected; genuine targets resolve per context");
    }
    return selection.proc;
}

PROC proxyWglGetDefaultProcAddress(LPCSTR name) {
    if (name == nullptr || name[0] == '\0') return nullptr;
    SystemOpenGL& system = systemOpenGL();
    if (!system.ensureLoaded()) return nullptr;
    // wglGetDefaultProcAddress is intentionally never wrapped and never routed
    // through context tables: it exposes the default/system implementation,
    // not the application's ICD dispatch surface. Measured on Windows 11
    // 26300 the genuine export returned null for legacy names, extensions and
    // unknown names; the existing genuine System32 export fallback is kept for
    // legacy callers and documented in docs/context-dispatch.md.
    PROC proc = system.callRealWglGetDefaultProcAddress(name);
    if (!isInvalidProc(proc)) return proc;
    proc = system.getExport(name);
    return isInvalidProc(proc) ? nullptr : proc;
}

HGLRC APIENTRY proxyWglCreateContext(HDC hdc) {
    SystemOpenGL& system = systemOpenGL();
    const HGLRC result = system.createContext(hdc);
    if (result != nullptr) {
        profiler().increment(Counter::ContextCreate, 1);
        contextDispatch().contextCreated(result);
    }
    return result;
}

BOOL APIENTRY proxyWglDeleteContext(HGLRC hglrc) {
    SystemOpenGL& system = systemOpenGL();
    const BOOL result = system.deleteContext(hglrc);
    if (result) {
        profiler().increment(Counter::ContextDelete, 1);
        contextDispatch().contextDestroyed(hglrc, true);
    }
    return result;
}

BOOL APIENTRY proxyWglMakeCurrent(HDC hdc, HGLRC hglrc) {
    SystemOpenGL& system = systemOpenGL();
    const BOOL result = system.makeCurrent(hdc, hglrc);
    if (result) {
        profiler().increment(Counter::ContextMakeCurrent, 1);
        contextDispatch().makeCurrent(hglrc, true);
    }
    return result;
}

HGLRC APIENTRY proxyWglCreateContextAttribsArb(HDC hdc, HGLRC share_context, const int* attribs) {
    void* target = nullptr;
    const auto table = acquireCurrentDispatchTable();
    if (!takeRealTarget(table, table ? table->wgl_create_context_attribs_arb : nullptr, &target)) {
        return nullptr;
    }
    auto fn = reinterpret_cast<PfnWglCreateContextAttribsArb>(target);
    const HGLRC result = fn(hdc, share_context, attribs);
    if (result != nullptr) {
        profiler().increment(Counter::ContextCreate, 1);
        contextDispatch().contextCreated(result);
    }
    return result;
}

BOOL APIENTRY proxyWglMakeContextCurrentArb(HDC draw_dc, HDC read_dc, HGLRC hglrc) {
    void* target = nullptr;
    const auto table = acquireCurrentDispatchTable();
    if (!takeRealTarget(table, table ? table->wgl_make_context_current_arb : nullptr, &target)) {
        return FALSE;
    }
    auto fn = reinterpret_cast<PfnWglMakeContextCurrent>(target);
    const BOOL result = fn(draw_dc, read_dc, hglrc);
    if (result) {
        profiler().increment(Counter::ContextMakeCurrent, 1);
        contextDispatch().makeCurrent(hglrc, true);
    }
    return result;
}

BOOL APIENTRY proxyWglMakeContextCurrentExt(HDC draw_dc, HDC read_dc, HGLRC hglrc) {
    void* target = nullptr;
    const auto table = acquireCurrentDispatchTable();
    if (!takeRealTarget(table, table ? table->wgl_make_context_current_ext : nullptr, &target)) {
        return FALSE;
    }
    auto fn = reinterpret_cast<PfnWglMakeContextCurrent>(target);
    const BOOL result = fn(draw_dc, read_dc, hglrc);
    if (result) {
        profiler().increment(Counter::ContextMakeCurrent, 1);
        contextDispatch().makeCurrent(hglrc, true);
    }
    return result;
}

}  // namespace arcgl
