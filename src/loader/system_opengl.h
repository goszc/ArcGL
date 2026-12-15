#pragma once

#include <windows.h>

#include <string>

#include "core/gl_types.h"

namespace arcgl {

// Owns the handle to the genuine, absolute-path Windows System32 opengl32.dll.
// Never loads a bare module name and never returns pointers from our own module.
class SystemOpenGL {
public:
    bool ensureLoaded();
    HMODULE module() const;
    const std::string& error() const;
    FARPROC getExport(const char* name) const;

    // Resolve an entry point exactly as the genuine runtime would, with
    // sentinel normalization and GL/WGL 1.1 export fallback.
    PROC resolveProc(const char* name) const;
    PROC callRealWglGetProcAddress(const char* name) const;
    PROC callRealWglGetDefaultProcAddress(const char* name) const;

private:
    HMODULE module_ = nullptr;
    std::wstring expected_path_;
    std::wstring actual_path_;
    std::string error_;
    RealWglGetProcAddressFn real_wgl_get_proc_ = nullptr;
    RealWglGetDefaultProcAddressFn real_wgl_get_default_proc_ = nullptr;
    bool attempted_ = false;
};

SystemOpenGL& systemOpenGL();
bool isInvalidProc(PROC proc);

}  // namespace arcgl
