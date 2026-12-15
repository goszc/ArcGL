#include "draw/indirect.h"

#include "profiling/profiler.h"

namespace arcgl {
namespace {
std::atomic<void*> g_real_count_arb{nullptr};
std::atomic<void*> g_real_count_core{nullptr};
std::atomic<void*> g_real_mdi{nullptr};
}  // namespace

void registerRealMultiDrawCountArb(void* proc) {
    g_real_count_arb.store(proc, std::memory_order_release);
}
void registerRealMultiDrawCountCore(void* proc) {
    g_real_count_core.store(proc, std::memory_order_release);
}
bool registerRealMultiDrawIndirect(void* proc) {
    const bool had = g_real_mdi.exchange(proc, std::memory_order_acq_rel) != nullptr;
    return had;
}

bool indirectCountSubstitutionAvailable() {
    // A generic wrapper cannot inspect GPU-generated command buffers safely;
    // substitute only with an application-specific, validated integration.
    return false;
}

void APIENTRY wrappedMultiDrawElementsIndirectCountArb(GLenum mode, GLenum type, const void* indirect,
                                                       GLintptr drawcount, GLsizei maxdrawcount,
                                                       GLsizei stride) {
    profiler().increment(Counter::IndirectCountCalls, 1);
    const auto real_fn =
        reinterpret_cast<PfnMultiDrawElementsIndirectCount>(g_real_count_arb.load(std::memory_order_acquire));
    if (real_fn == nullptr) return;
    profiler().increment(Counter::IndirectCountForwarded, 1);
    real_fn(mode, type, indirect, drawcount, maxdrawcount, stride);
}

void APIENTRY wrappedMultiDrawElementsIndirectCountCore(GLenum mode, GLenum type, const void* indirect,
                                                        GLintptr drawcount, GLsizei maxdrawcount,
                                                        GLsizei stride) {
    profiler().increment(Counter::IndirectCountCalls, 1);
    const auto real_fn =
        reinterpret_cast<PfnMultiDrawElementsIndirectCount>(g_real_count_core.load(std::memory_order_acquire));
    if (real_fn == nullptr) return;
    profiler().increment(Counter::IndirectCountForwarded, 1);
    real_fn(mode, type, indirect, drawcount, maxdrawcount, stride);
}

}  // namespace arcgl
