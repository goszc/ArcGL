#include "core/logger.h"

#include <windows.h>

#include <cstdio>
#include <cwchar>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

namespace arcgl {
namespace {

std::mutex g_log_mutex;
std::wstring g_log_path;

std::string wideToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, out.data(), size, nullptr, nullptr);
    return out;
}

}  // namespace

std::wstring timestampUtc() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    wchar_t buffer[64]{};
    swprintf(buffer, std::size(buffer), L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", st.wYear, st.wMonth,
             st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buffer;
}

void configureLogger(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    g_log_path = path;
}

void logLine(const std::string& line) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    static bool debug_emitted = false;
    if (!debug_emitted) {
        OutputDebugStringA("[ArcGL] ");
        OutputDebugStringA(line.c_str());
        OutputDebugStringA("\n");
        debug_emitted = true;
    }
    if (g_log_path.empty()) {
        return;
    }
    HANDLE file = CreateFileW(g_log_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    const std::string entry = wideToUtf8(timestampUtc()) + " [ArcGL] " + line + "\n";
    DWORD written = 0;
    WriteFile(file, entry.data(), static_cast<DWORD>(entry.size()), &written, nullptr);
    CloseHandle(file);
}

}  // namespace arcgl
