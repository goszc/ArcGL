#include "loader/system_opengl.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <mutex>
#include <string>

#include "core/gl_types.h"
#include "core/logger.h"

namespace arcgl {
namespace {

std::mutex g_loader_mutex;
SystemOpenGL g_system_opengl;

std::wstring normalizePath(const std::wstring& input) {
    if (input.empty()) return {};
    std::wstring buffer(input.size() + 32, L'\0');
    DWORD length = GetFullPathNameW(input.c_str(), static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
    if (length == 0) return input;
    if (length >= buffer.size()) {
        buffer.resize(length + 1);
        length = GetFullPathNameW(input.c_str(), static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
        if (length == 0 || length >= buffer.size()) return input;
    }
    buffer.resize(length);
    std::replace(buffer.begin(), buffer.end(), L'/', L'\\');
    if (buffer.rfind(L"\\\\?\\", 0) == 0) {
        buffer.erase(0, 4);
    }
    return buffer;
}

bool equalsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    }
    return true;
}

bool sameModule(HMODULE a, HMODULE b) {
    return a != nullptr && b != nullptr && a == b;
}

std::wstring currentModulePath(HMODULE module) {
    std::wstring buffer(MAX_PATH * 4, L'\0');
    DWORD length = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0) return {};
    if (length >= buffer.size()) {
        buffer.resize(length + 1);
        length = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0 || length >= buffer.size()) return {};
    }
    buffer.resize(length);
    return normalizePath(buffer);
}

std::string narrowAscii(const std::wstring& value) {
    std::string out;
    out.reserve(value.size());
    for (wchar_t c : value) {
        out.push_back(c < 128 ? static_cast<char>(c) : '?');
    }
    return out;
}

HMODULE selfModuleHandle() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&normalizePath), &self);
    return self;
}

}  // namespace

bool SystemOpenGL::ensureLoaded() {
    if (loaded_.load(std::memory_order_acquire)) return true;
    std::lock_guard<std::mutex> lock(g_loader_mutex);
    if (attempted_) {
        return module_ != nullptr;
    }
    attempted_ = true;

    std::wstring system_dir(MAX_PATH * 4, L'\0');
    UINT length = GetSystemDirectoryW(system_dir.data(), static_cast<UINT>(system_dir.size()));
    if (length == 0 || length >= system_dir.size()) {
        error_ = "GetSystemDirectoryW failed";
        logLine("loader: " + error_);
        return false;
    }
    system_dir.resize(length);
    std::filesystem::path system_path = std::filesystem::path(system_dir) / L"opengl32.dll";
    expected_path_ = normalizePath(system_path.wstring());

    // Check that the trusted path is inside System32 and does not resolve to self.
    const std::wstring self_path = currentModulePath(selfModuleHandle());
    if (!self_path.empty() && equalsIgnoreCase(self_path, expected_path_)) {
        error_ = "refusing recursive load of ArcGL as system opengl32.dll";
        logLine("loader: " + error_);
        return false;
    }

    HMODULE loaded = LoadLibraryExW(expected_path_.c_str(), nullptr,
                                    LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    if (loaded == nullptr) {
        error_ = "LoadLibraryExW failed for genuine System32 opengl32.dll (error " +
                 std::to_string(GetLastError()) + ")";
        logLine("loader: " + error_);
        return false;
    }

    const std::wstring loaded_path = currentModulePath(loaded);
    if (!equalsIgnoreCase(loaded_path, expected_path_)) {
        FreeLibrary(loaded);
        error_ = "loaded OpenGL module path failed System32 verification";
        logLine("loader: " + error_);
        return false;
    }
    if (sameModule(loaded, selfModuleHandle())) {
        FreeLibrary(loaded);
        error_ = "loaded module is ArcGL itself";
        logLine("loader: " + error_);
        return false;
    }

    real_wgl_get_proc_ = reinterpret_cast<RealWglGetProcAddressFn>(GetProcAddress(loaded, "wglGetProcAddress"));
    real_wgl_get_default_proc_ =
        reinterpret_cast<RealWglGetDefaultProcAddressFn>(GetProcAddress(loaded, "wglGetDefaultProcAddress"));
    if (real_wgl_get_proc_ == nullptr) {
        FreeLibrary(loaded);
        error_ = "genuine opengl32.dll has no wglGetProcAddress export";
        logLine("loader: " + error_);
        return false;
    }

    // Cache stable System32 WGL 1.1 exports separately from context-dependent
    // extension pointers. These are immutable module exports, not per-context
    // ICD dispatch entries.
    get_current_context_ =
        reinterpret_cast<PfnWglGetCurrentContext>(GetProcAddress(loaded, "wglGetCurrentContext"));
    create_context_ = reinterpret_cast<PfnWglCreateContext>(GetProcAddress(loaded, "wglCreateContext"));
    delete_context_ = reinterpret_cast<PfnWglDeleteContext>(GetProcAddress(loaded, "wglDeleteContext"));
    make_current_ = reinterpret_cast<PfnWglMakeCurrent>(GetProcAddress(loaded, "wglMakeCurrent"));

    module_ = loaded;
    actual_path_ = loaded_path;
    loaded_.store(true, std::memory_order_release);
    logLine("loader: loaded genuine OpenGL runtime from trusted System32 path ("
            + narrowAscii(std::filesystem::path(loaded_path).filename().wstring()) + ")");
    return true;
}

HMODULE SystemOpenGL::module() const {
    return loaded_.load(std::memory_order_acquire) ? module_ : nullptr;
}

const std::string& SystemOpenGL::error() const {
    return error_;
}

FARPROC SystemOpenGL::getExport(const char* name) const {
    if (!loaded_.load(std::memory_order_acquire) || module_ == nullptr || name == nullptr) return nullptr;
    return GetProcAddress(module_, name);
}

FARPROC SystemOpenGL::getExportCached(const char* name) const {
    if (!loaded_.load(std::memory_order_acquire) || name == nullptr) return nullptr;
    struct Slot {
        const char* name;
        std::atomic<FARPROC> proc;
        explicit Slot(const char* n)
            : name(n), proc(reinterpret_cast<FARPROC>(static_cast<std::intptr_t>(1))) {}
    };
    static Slot slots[] = {
        Slot("wglCreateContext"),      Slot("wglDeleteContext"),        Slot("wglMakeCurrent"),
        Slot("wglGetCurrentContext"),  Slot("wglGetCurrentDC"),         Slot("wglShareLists"),
        Slot("wglCopyContext"),        Slot("wglChoosePixelFormat"),    Slot("wglDescribePixelFormat"),
        Slot("wglGetPixelFormat"),     Slot("wglSetPixelFormat"),       Slot("wglSwapBuffers"),
        Slot("wglSwapLayerBuffers"),   Slot("wglSwapMultipleBuffers"),  Slot("wglCreateLayerContext"),
        Slot("wglDescribeLayerPlane"), Slot("wglGetLayerPaletteEntries"),
        Slot("wglSetLayerPaletteEntries"), Slot("wglRealizeLayerPalette"),
        Slot("wglUseFontBitmapsA"),    Slot("wglUseFontBitmapsW"),      Slot("wglUseFontOutlinesA"),
        Slot("wglUseFontOutlinesW"),
    };
    const FARPROC sentinel = reinterpret_cast<FARPROC>(static_cast<std::intptr_t>(1));
    for (Slot& slot : slots) {
        if (std::strcmp(slot.name, name) != 0) continue;
        FARPROC cached = slot.proc.load(std::memory_order_acquire);
        if (cached != sentinel) return cached;
        cached = getExport(name);
        slot.proc.store(cached, std::memory_order_release);
        return cached;
    }
    return getExport(name);
}

PROC SystemOpenGL::callRealWglGetProcAddress(const char* name) const {
    if (!loaded_.load(std::memory_order_acquire) || real_wgl_get_proc_ == nullptr || name == nullptr) {
        return nullptr;
    }
    return real_wgl_get_proc_(name);
}

PROC SystemOpenGL::callRealWglGetDefaultProcAddress(const char* name) const {
    if (!loaded_.load(std::memory_order_acquire) || real_wgl_get_default_proc_ == nullptr || name == nullptr) {
        return nullptr;
    }
    return real_wgl_get_default_proc_(name);
}

PROC SystemOpenGL::resolveProc(const char* name) const {
    if (!loaded_.load(std::memory_order_acquire) || module_ == nullptr || name == nullptr ||
        name[0] == '\0') {
        return nullptr;
    }
    PROC proc = callRealWglGetProcAddress(name);
    if (!isInvalidProc(proc)) {
        return proc;
    }
    proc = getExport(name);
    if (!isInvalidProc(proc)) {
        return proc;
    }
    return nullptr;
}

HGLRC SystemOpenGL::currentContext() {
    if (!ensureLoaded()) return nullptr;
    return get_current_context_ ? get_current_context_() : nullptr;
}

HGLRC SystemOpenGL::createContext(HDC hdc) {
    if (!ensureLoaded()) return nullptr;
    return create_context_ ? create_context_(hdc) : nullptr;
}

BOOL SystemOpenGL::deleteContext(HGLRC hglrc) {
    if (!ensureLoaded()) return FALSE;
    return delete_context_ ? delete_context_(hglrc) : FALSE;
}

BOOL SystemOpenGL::makeCurrent(HDC hdc, HGLRC hglrc) {
    if (!ensureLoaded()) return FALSE;
    return make_current_ ? make_current_(hdc, hglrc) : FALSE;
}

SystemOpenGL& systemOpenGL() {
    return g_system_opengl;
}

}  // namespace arcgl
