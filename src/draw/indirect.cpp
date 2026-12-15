#include "draw/indirect.h"

#include "interception/context_dispatch.h"
#include "profiling/profiler.h"

namespace arcgl {
namespace {

void countUnresolvedCall() {
    profiler().increment(Counter::ContextDispatchUnresolvedCalls, 1);
}

}  // namespace

bool indirectCountSubstitutionAvailable() {
    // A generic wrapper cannot inspect GPU-generated command buffers safely;
    // substitute only with an application-specific, validated integration.
    return false;
}

void APIENTRY wrappedMultiDrawElementsIndirectCountArb(GLenum mode, GLenum type, const void* indirect,
                                                       GLintptr drawcount, GLsizei maxdrawcount,
                                                       GLsizei stride) {
    profiler().increment(Counter::IndirectCountCalls, 1);
    const auto table = acquireCurrentDispatchTable();
    if (!table || table->multi_draw_count_arb == nullptr) {
        countUnresolvedCall();
        return;
    }
    const auto real_fn = reinterpret_cast<PfnMultiDrawElementsIndirectCount>(table->multi_draw_count_arb);
    profiler().increment(Counter::IndirectCountForwarded, 1);
    real_fn(mode, type, indirect, drawcount, maxdrawcount, stride);
}

void APIENTRY wrappedMultiDrawElementsIndirectCountCore(GLenum mode, GLenum type, const void* indirect,
                                                        GLintptr drawcount, GLsizei maxdrawcount,
                                                        GLsizei stride) {
    profiler().increment(Counter::IndirectCountCalls, 1);
    const auto table = acquireCurrentDispatchTable();
    if (!table || table->multi_draw_count_core == nullptr) {
        countUnresolvedCall();
        return;
    }
    const auto real_fn = reinterpret_cast<PfnMultiDrawElementsIndirectCount>(table->multi_draw_count_core);
    profiler().increment(Counter::IndirectCountForwarded, 1);
    real_fn(mode, type, indirect, drawcount, maxdrawcount, stride);
}

}  // namespace arcgl
