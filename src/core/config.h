#pragma once

#include <windows.h>

#include <string>

namespace arcgl {

enum class TriState {
    Auto,
    Off,
    On,
};

struct Config {
    bool safe_mode = false;
    bool profiling = false;
    bool state_cache = false;
    TriState framebuffer_clear_workaround = TriState::Auto;
    bool indirect_draw_workaround = false;
    bool shader_cache = false;
    bool raster_election = false;
    bool experimental = false;
    std::string profile = "auto";
    std::wstring config_path;
    std::wstring log_path;
    std::wstring stats_path;
};

// Parses only the explicit key=value format documented in docs/installation.md.
// Unknown keys and invalid values are ignored (fail-open defaults).
void applyConfigLine(Config& config, const std::string& line);
Config parseConfigText(const std::string& text);

// Loads config from ARCGL_CONFIG or <moduleDir>\arcgl.cfg, then applies ARCGL_*
// environment overrides. Relative log/stats paths are resolved against moduleDir.
Config loadConfig(HMODULE self_module);

}  // namespace arcgl
