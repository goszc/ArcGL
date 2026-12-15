#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "core/config.h"
#include "hardware/hardware.h"

namespace arcgl {

enum class Counter : size_t {
    FramebufferClearCalls = 0,
    FramebufferClearWrapped,
    FramebufferClearPassThrough,
    FramebufferWorkaroundNs,
    FramebufferClearRepaired,
    FramebufferClearPassThroughDisabled,
    FramebufferClearPassThroughUnsupportedBuffer,
    FramebufferClearPassThroughInvalidArgument,
    FramebufferClearPassThroughUnverifiedProfile,
    FramebufferClearPassThroughUnverifiedOperation,
    FramebufferClearPassThroughZeroTarget,
    FramebufferClearPassThroughInvalidTarget,
    FramebufferClearPassThroughAlreadyBound,
    FramebufferClearPassThroughIncompleteFramebuffer,
    FramebufferClearPassThroughFallbackUnavailable,
    FramebufferClearPassThroughMissingReal,
    IndirectCountCalls,
    IndirectCountForwarded,
    WglGetProcAddressCalls,
    WglGetProcAddressWrapped,
    WglGetProcAddressFallback,
    ContextCreate,
    ContextDelete,
    ContextMakeCurrent,
    ContextDispatchUnresolvedCalls,
    Count,
};

class Profiler {
public:
    void increment(Counter counter, std::uint64_t amount = 1);
    void addNanoseconds(Counter counter, std::uint64_t ns);
    std::uint64_t value(Counter counter) const;
    void reset();
    std::string snapshotJson(const Config& config, const HardwareInfo* hardware) const;
    bool writeSnapshot(const Config& config, const HardwareInfo* hardware, const std::wstring& path) const;

private:
    std::atomic<std::uint64_t> counters_[static_cast<size_t>(Counter::Count)]{};
};

Profiler& profiler();
void ensureProfilerExitHook();
void flushProfilerAtExit();
const char* counterName(Counter counter);

}  // namespace arcgl
