#include "core/config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace arcgl {
namespace {

std::string trim(const std::string& value) {
    size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool parseBool(const std::string& raw, bool& out) {
    const std::string value = lower(trim(raw));
    if (value == "1" || value == "true" || value == "on" || value == "yes") {
        out = true;
        return true;
    }
    if (value == "0" || value == "false" || value == "off" || value == "no") {
        out = false;
        return true;
    }
    return false;
}

bool parseTriState(const std::string& raw, TriState& out) {
    const std::string value = lower(trim(raw));
    if (value == "auto") {
        out = TriState::Auto;
        return true;
    }
    if (value == "1" || value == "true" || value == "on" || value == "yes") {
        out = TriState::On;
        return true;
    }
    if (value == "0" || value == "false" || value == "off" || value == "no") {
        out = TriState::Off;
        return true;
    }
    return false;
}

std::wstring widen(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
    if (size <= 1) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(size - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, wide.data(), size);
    return wide;
}

std::wstring moduleDirectory(HMODULE module) {
    wchar_t buffer[MAX_PATH * 4]{};
    const DWORD length = GetModuleFileNameW(module, buffer, static_cast<DWORD>(std::size(buffer)));
    if (length == 0 || length >= std::size(buffer)) {
        return {};
    }
    std::filesystem::path path(buffer);
    return path.parent_path().wstring();
}

std::wstring resolvePath(const std::wstring& module_dir, const std::wstring& raw) {
    if (raw.empty()) {
        return {};
    }
    std::filesystem::path path(raw);
    if (path.is_absolute()) {
        return path.lexically_normal().wstring();
    }
    return (std::filesystem::path(module_dir) / path).lexically_normal().wstring();
}

std::wstring envValue(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring value(needed, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    if (written == 0 || written >= needed) {
        return {};
    }
    value.resize(written);
    return value;
}

std::string narrow(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string result(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, result.data(), size, nullptr, nullptr);
    return result;
}

void applyKey(Config& config, const std::string& key, const std::string& value) {
    bool flag = false;
    if (key == "safe_mode") {
        if (parseBool(value, flag)) config.safe_mode = flag;
    } else if (key == "profiling") {
        if (parseBool(value, flag)) config.profiling = flag;
    } else if (key == "state_cache") {
        if (parseBool(value, flag)) config.state_cache = flag;
    } else if (key == "framebuffer_clear_workaround") {
        TriState state = TriState::Auto;
        if (parseTriState(value, state)) config.framebuffer_clear_workaround = state;
    } else if (key == "indirect_draw_workaround") {
        if (parseBool(value, flag)) config.indirect_draw_workaround = flag;
    } else if (key == "shader_cache") {
        if (parseBool(value, flag)) config.shader_cache = flag;
    } else if (key == "raster_election") {
        if (parseBool(value, flag)) config.raster_election = flag;
    } else if (key == "experimental") {
        if (parseBool(value, flag)) config.experimental = flag;
    } else if (key == "profile") {
        const std::string trimmed = trim(value);
        if (!trimmed.empty()) config.profile = trimmed;
    } else if (key == "log_file") {
        config.log_path = widen(trim(value));
    } else if (key == "stats_file") {
        config.stats_path = widen(trim(value));
    }
}

}  // namespace

void applyConfigLine(Config& config, const std::string& line) {
    const std::string trimmed = trim(line);
    if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';' || trimmed[0] == '[') {
        return;
    }
    const size_t equals = trimmed.find('=');
    if (equals == std::string::npos) {
        return;
    }
    const std::string key = lower(trim(trimmed.substr(0, equals)));
    const std::string value = trim(trimmed.substr(equals + 1));
    applyKey(config, key, value);
}

Config parseConfigText(const std::string& text) {
    Config config;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        applyConfigLine(config, line);
    }
    return config;
}

Config loadConfig(HMODULE self_module) {
    Config config;
    const std::wstring module_dir = moduleDirectory(self_module);

    std::wstring config_path = envValue(L"ARCGL_CONFIG");
    if (config_path.empty() && !module_dir.empty()) {
        config_path = (std::filesystem::path(module_dir) / L"arcgl.cfg").wstring();
    }
    config.config_path = config_path;

    if (!config_path.empty()) {
        std::ifstream file{std::filesystem::path(config_path)};
        if (file.is_open()) {
            std::string line;
            while (std::getline(file, line)) {
                applyConfigLine(config, line);
            }
        }
    }

    struct EnvOverride {
        const wchar_t* name;
        const char* key;
    };
    static const EnvOverride kOverrides[] = {
        {L"ARCGL_SAFE_MODE", "safe_mode"},
        {L"ARCGL_PROFILING", "profiling"},
        {L"ARCGL_STATE_CACHE", "state_cache"},
        {L"ARCGL_FRAMEBUFFER_CLEAR_WORKAROUND", "framebuffer_clear_workaround"},
        {L"ARCGL_INDIRECT_DRAW_WORKAROUND", "indirect_draw_workaround"},
        {L"ARCGL_SHADER_CACHE", "shader_cache"},
        {L"ARCGL_EXPERIMENTAL", "experimental"},
        {L"ARCGL_PROFILE", "profile"},
    };
    for (const auto& item : kOverrides) {
        const std::wstring value = envValue(item.name);
        if (!value.empty()) {
            applyKey(config, item.key, narrow(value));
        }
    }

    const std::wstring env_log = envValue(L"ARCGL_LOG_FILE");
    if (!env_log.empty()) config.log_path = env_log;
    const std::wstring env_stats = envValue(L"ARCGL_STATS_PATH");
    if (!env_stats.empty()) config.stats_path = env_stats;

    if (config.log_path == L"off" || config.log_path == L"none" || config.log_path == L"-") {
        config.log_path.clear();
    } else {
        config.log_path = resolvePath(module_dir, config.log_path);
    }
    config.stats_path = resolvePath(module_dir, config.stats_path);
    if (config.stats_path.empty() && config.profiling && !module_dir.empty()) {
        config.stats_path = (std::filesystem::path(module_dir) / L"arcgl_stats.json").wstring();
    }
    return config;
}

}  // namespace arcgl
