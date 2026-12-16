#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "core/gl_types.h"
#include "hardware/profile.h"

namespace arcgl {

// Non-DSA fallback entry points used by the framebuffer-clear compatibility
// module. They are resolved per context from the genuine system runtime, the
// same way as every other context-dependent GL entry point.
struct ClearDriverApi {
    PfnIsFramebuffer is_framebuffer = nullptr;
    PfnGetIntegerv get_integerv = nullptr;
    PfnBindFramebuffer bind_framebuffer = nullptr;
    PfnClearBufferfv clear_buffer_fv = nullptr;
    PfnClearBufferiv clear_buffer_iv = nullptr;
    PfnClearBufferfi clear_buffer_fi = nullptr;
    PfnCheckNamedFramebufferStatus check_named_framebuffer_status = nullptr;
    bool ready = false;
};

// Immutable dispatch snapshot for one context lifetime (HGLRC + generation).
// Published through std::shared_ptr; never mutated after construction.
struct ContextDispatchTable {
    HGLRC handle = nullptr;
    std::uint64_t generation = 0;

    HardwareInfo hardware;

    void* shader_source = nullptr;
    void* clear_named_fv = nullptr;
    void* clear_named_iv = nullptr;
    void* clear_named_fi = nullptr;

    // Core and ARB entry points are deliberately distinct names and pointers.
    void* multi_draw_count_arb = nullptr;
    void* multi_draw_count_core = nullptr;

    void* wgl_create_context_attribs_arb = nullptr;
    void* wgl_make_context_current_arb = nullptr;
    void* wgl_make_context_current_ext = nullptr;

    ClearDriverApi clear_driver;
};

struct ContextDispatchEnvironment {
    // Returns the genuine system wglGetCurrentContext() result (never changes
    // the application's current context).
    HGLRC (*get_current_context)() = nullptr;
    // Resolves a genuine name for the current context using the trusted system
    // runtime only (sentinel values may be returned; the manager normalizes).
    PROC (*resolve_proc)(const char* name) = nullptr;
};

// Tracks per-context dispatch tables keyed by HGLRC identity and a monotonic
// generation. The hot path reads a thread-local snapshot guarded by an atomic
// mutation epoch; only cache misses and observed lifecycle events take a lock.
class ContextDispatchManager {
public:
    explicit ContextDispatchManager(ContextDispatchEnvironment environment);

    ContextDispatchManager(const ContextDispatchManager&) = delete;
    ContextDispatchManager& operator=(const ContextDispatchManager&) = delete;

    // Returns the immutable table for the currently active genuine context, or
    // null when no context is current. Never caches/poisons state on null.
    std::shared_ptr<const ContextDispatchTable> acquireCurrentTable();

    // Hardware profile for the current context (empty when none is current).
    HardwareInfo currentHardwareInfo();

    // Lifecycle notifications. Callers must invoke these only after the
    // genuine WGL operation succeeded; failed calls must not invalidate state.
    void contextCreated(HGLRC hglrc);
    void contextDestroyed(HGLRC hglrc, bool succeeded);
    void makeCurrent(HGLRC hglrc, bool succeeded);

    std::uint64_t mutationEpoch() const { return epoch_.load(std::memory_order_acquire); }
    std::uint64_t generationForHandle(HGLRC hglrc) const;

private:
    std::shared_ptr<const ContextDispatchTable> buildTableLocked(HGLRC handle, std::uint64_t generation);
    HardwareInfo probeHardware() const;
    void* resolveChecked(const char* name) const;

    ContextDispatchEnvironment environment_;
    std::uint64_t instance_id_ = 0;
    mutable std::mutex mutex_;
    std::unordered_map<HGLRC, std::shared_ptr<const ContextDispatchTable>> tables_;
    std::unordered_map<HGLRC, std::uint64_t> generations_;
    std::uint64_t next_generation_ = 0;
    std::atomic<std::uint64_t> epoch_{0};
};

// Production singleton (defined in interception/dispatch.cpp).
ContextDispatchManager& contextDispatch();

// Acquires the current context's immutable dispatch snapshot. Wrappers use this
// adapter instead of process-global real function pointers.
std::shared_ptr<const ContextDispatchTable> acquireCurrentDispatchTable();

}  // namespace arcgl
