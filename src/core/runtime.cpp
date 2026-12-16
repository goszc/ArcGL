#include "core/runtime.h"

#include <mutex>
#include <string>

#include "core/logger.h"
#include "profiling/profiler.h"

namespace arcgl {
namespace {

std::once_flag g_config_once;
Config g_config;
HMODULE g_self_module = nullptr;

std::string boolText(bool value) {
    return value ? "true" : "false";
}

std::string triText(TriState value) {
    switch (value) {
        case TriState::Auto: return "auto";
        case TriState::Off: return "off";
        case TriState::On: return "on";
    }
    return "auto";
}

}  // namespace

void setSelfModule(HMODULE module) {
    g_self_module = module;
}

HMODULE selfModule() {
    if (g_self_module == nullptr) {
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&selfModule), &module)) {
            g_self_module = module;
        }
    }
    return g_self_module;
}

const Config& runtimeConfig() {
    std::call_once(g_config_once, []() {
        HMODULE module = selfModule();
        g_config = loadConfig(module);
        configureLogger(g_config.log_path);
        logLine("runtime config loaded: safe_mode=" + boolText(g_config.safe_mode) +
                " profiling=" + boolText(g_config.profiling) +
                " state_cache=" + boolText(g_config.state_cache) +
                " framebuffer_clear_workaround=" + triText(g_config.framebuffer_clear_workaround) +
                " indirect_draw_workaround=" + boolText(g_config.indirect_draw_workaround) +
                " shader_cache=" + boolText(g_config.shader_cache) +
                " raster_election=" + boolText(g_config.raster_election) +
                " experimental=" + boolText(g_config.experimental) + " profile=" + g_config.profile);
        ensureProfilerExitHook();
    });
    return g_config;
}

}  // namespace arcgl
