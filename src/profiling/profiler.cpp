#include "profiling/profiler.h"

#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>

#include "core/logger.h"
#include "core/runtime.h"

namespace arcgl {
namespace {

std::mutex g_flush_mutex;
std::once_flag g_exit_once;

std::string jsonEscape(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (char c : input) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
                else out.push_back('?');
        }
    }
    return out;
}

std::string boolText(bool value) {
    return value ? "true" : "false";
}

std::string wideToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, out.data(), size, nullptr, nullptr);
    return out;
}

void flushAtExit() {
    Config config_copy = runtimeConfig();
    const HardwareInfo hw = currentHardwareInfo();
    profiler().writeSnapshot(config_copy, hw.detected ? &hw : nullptr, config_copy.stats_path);
}

}  // namespace

Profiler& profiler() {
    // Function-local static initialization is thread-safe (C++11 and later).
    static Profiler instance;
    return instance;
}

void ensureProfilerExitHook() {
    std::call_once(g_exit_once, []() { std::atexit(flushAtExit); });
}

void flushProfilerAtExit() {
    flushAtExit();
}

void Profiler::increment(Counter counter, std::uint64_t amount) {
    counters_[static_cast<size_t>(counter)].fetch_add(amount, std::memory_order_relaxed);
}

void Profiler::addNanoseconds(Counter counter, std::uint64_t ns) {
    increment(counter, ns);
}

std::uint64_t Profiler::value(Counter counter) const {
    return counters_[static_cast<size_t>(counter)].load(std::memory_order_relaxed);
}

void Profiler::reset() {
    for (auto& counter : counters_) {
        counter.store(0, std::memory_order_relaxed);
    }
}

const char* counterName(Counter counter) {
    switch (counter) {
        case Counter::FramebufferClearCalls: return "framebuffer_clear_calls";
        case Counter::FramebufferClearWrapped: return "framebuffer_clear_wrapped";
        case Counter::FramebufferClearPassThrough: return "framebuffer_clear_passthrough";
        case Counter::FramebufferWorkaroundNs: return "framebuffer_workaround_ns";
        case Counter::FramebufferClearRepaired: return "framebuffer_clear_repaired";
        case Counter::FramebufferClearPassThroughDisabled:
            return "framebuffer_clear_passthrough_disabled";
        case Counter::FramebufferClearPassThroughUnsupportedBuffer:
            return "framebuffer_clear_passthrough_unsupported_buffer";
        case Counter::FramebufferClearPassThroughInvalidArgument:
            return "framebuffer_clear_passthrough_invalid_argument";
        case Counter::FramebufferClearPassThroughUnverifiedProfile:
            return "framebuffer_clear_passthrough_unverified_profile";
        case Counter::FramebufferClearPassThroughUnverifiedOperation:
            return "framebuffer_clear_passthrough_unverified_operation";
        case Counter::FramebufferClearPassThroughZeroTarget:
            return "framebuffer_clear_passthrough_zero_target";
        case Counter::FramebufferClearPassThroughInvalidTarget:
            return "framebuffer_clear_passthrough_invalid_target";
        case Counter::FramebufferClearPassThroughAlreadyBound:
            return "framebuffer_clear_passthrough_already_bound";
        case Counter::FramebufferClearPassThroughIncompleteFramebuffer:
            return "framebuffer_clear_passthrough_incomplete_framebuffer";
        case Counter::FramebufferClearPassThroughFallbackUnavailable:
            return "framebuffer_clear_passthrough_fallback_unavailable";
        case Counter::FramebufferClearPassThroughMissingReal:
            return "framebuffer_clear_passthrough_missing_real";
        case Counter::IndirectCountCalls: return "indirect_count_calls";
        case Counter::IndirectCountForwarded: return "indirect_count_forwarded";
        case Counter::WglGetProcAddressCalls: return "wgl_get_proc_address_calls";
        case Counter::WglGetProcAddressWrapped: return "wgl_get_proc_address_wrapped";
        case Counter::WglGetProcAddressFallback: return "wgl_get_proc_address_fallback";
        case Counter::ContextCreate: return "context_create";
        case Counter::ContextDelete: return "context_delete";
        case Counter::ContextMakeCurrent: return "context_make_current";
        case Counter::ContextDispatchUnresolvedCalls: return "context_dispatch_unresolved_calls";
        case Counter::Count: return "unknown";
    }
    return "unknown";
}

std::string Profiler::snapshotJson(const Config& config, const HardwareInfo* hardware) const {
    std::ostringstream out;
    out << "{\n";
    out << "  \"schema\": \"arcgl.stats.v1\",\n";
    out << "  \"timestampUtc\": \"" << wideToUtf8(timestampUtc()) << "\",\n";
    out << "  \"config\": {";
    out << "\"safe_mode\": " << boolText(config.safe_mode) << ", ";
    out << "\"profiling\": " << boolText(config.profiling) << ", ";
    out << "\"indirect_draw_workaround\": " << boolText(config.indirect_draw_workaround);
    out << "},\n";
    if (hardware != nullptr && hardware->detected) {
        out << "  \"hardware\": {";
        out << "\"vendor\": \"" << jsonEscape(hardware->vendor) << "\", ";
        out << "\"renderer\": \"" << jsonEscape(hardware->renderer) << "\", ";
        out << "\"version\": \"" << jsonEscape(hardware->version) << "\", ";
        out << "\"driverBuild\": \"" << jsonEscape(hardware->driver_build) << "\", ";
        out << "\"verifiedFramebufferProfile\": " << boolText(hardware->verified_framebuffer_profile);
        out << "},\n";
    } else {
        out << "  \"hardware\": null,\n";
    }
    out << "  \"counters\": {\n";
    const size_t count = static_cast<size_t>(Counter::Count);
    for (size_t i = 0; i < count; ++i) {
        out << "    \"" << counterName(static_cast<Counter>(i)) << "\": " << value(static_cast<Counter>(i));
        if (i + 1 < count) out << ",";
        out << "\n";
    }
    out << "  }\n";
    out << "}\n";
    return out.str();
}

bool Profiler::writeSnapshot(const Config& config, const HardwareInfo* hardware,
                             const std::wstring& path) const {
    if (path.empty()) return false;
    std::lock_guard<std::mutex> lock(g_flush_mutex);
    const std::wstring tmp = path + L".tmp";
    HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const std::string json = snapshotJson(config, hardware);
    DWORD written = 0;
    const BOOL ok = WriteFile(file, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
    CloseHandle(file);
    if (!ok || written != json.size()) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

}  // namespace arcgl
