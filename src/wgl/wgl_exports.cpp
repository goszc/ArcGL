// Keep WGL prototypes out of dllimport so ArcGL can define its provider exports.
#define _GDI32_
#define WINGDIAPI
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>

#include "core/config.h"
#include "core/export.h"
#include "core/logger.h"
#include "core/runtime.h"
#ifdef _MSC_VER
#define ARCGL_WGL_API
#define ARCGL_WGL_FN(name) arcgl_##name
#else
#define ARCGL_WGL_API ARCGL_API
#define ARCGL_WGL_FN(name) name
#endif

#include "hardware/hardware.h"
#include "interception/dispatch.h"
#include "loader/system_opengl.h"
#include "profiling/profiler.h"

// Declarations that are not present in some SDK headers, kept ABI-identical to
// the exports of the genuine Windows opengl32.dll.
extern "C" {
int WINAPI wglChoosePixelFormat(HDC hdc, const PIXELFORMATDESCRIPTOR* ppfd);
int WINAPI wglDescribePixelFormat(HDC hdc, int ipfd, UINT cjpfd, LPPIXELFORMATDESCRIPTOR ppfd);
int WINAPI wglGetPixelFormat(HDC hdc);
BOOL WINAPI wglSetPixelFormat(HDC hdc, int ipfd, const PIXELFORMATDESCRIPTOR* ppfd);
BOOL WINAPI wglSwapBuffers(HDC hdc);
}

namespace arcgl {
namespace {

PROC resolveWgl(const char* name) {
    SystemOpenGL& system = systemOpenGL();
    if (!system.ensureLoaded()) return nullptr;
    PROC proc = system.getExport(name);
    return isInvalidProc(proc) ? nullptr : proc;
}

template <typename Fn>
Fn resolveTyped(const char* name) {
    return reinterpret_cast<Fn>(resolveWgl(name));
}

}  // namespace
}  // namespace arcgl

extern "C" {

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        arcgl::setSelfModule(instance);
    }
    return TRUE;
}

ARCGL_API const char* WINAPI ArcGL_Version() {
    return "0.1.0-dev";
}

ARCGL_API BOOL WINAPI ArcGL_FlushStats() {
    const arcgl::Config config_copy = arcgl::runtimeConfig();
    const arcgl::HardwareInfo hw = arcgl::currentHardwareInfo();
    return arcgl::profiler().writeSnapshot(config_copy, hw.detected ? &hw : nullptr,
                                           config_copy.stats_path)
               ? TRUE
               : FALSE;
}

ARCGL_WGL_API PROC WINAPI ARCGL_WGL_FN(wglGetProcAddress)(LPCSTR name) {
    return arcgl::proxyWglGetProcAddress(name);
}

ARCGL_WGL_API PROC WINAPI ARCGL_WGL_FN(wglGetDefaultProcAddress)(LPCSTR name) {
    return arcgl::proxyWglGetDefaultProcAddress(name);
}

ARCGL_WGL_API HGLRC WINAPI ARCGL_WGL_FN(wglCreateContext)(HDC hdc) {
    using Fn = decltype(&wglCreateContext);
    auto fn = arcgl::resolveTyped<Fn>("wglCreateContext");
    const HGLRC result = fn ? fn(hdc) : nullptr;
    if (result != nullptr) arcgl::profiler().increment(arcgl::Counter::ContextCreate, 1);
    return result;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglDeleteContext)(HGLRC hglrc) {
    using Fn = decltype(&wglDeleteContext);
    auto fn = arcgl::resolveTyped<Fn>("wglDeleteContext");
    const BOOL result = fn ? fn(hglrc) : FALSE;
    if (result) arcgl::profiler().increment(arcgl::Counter::ContextDelete, 1);
    return result;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglMakeCurrent)(HDC hdc, HGLRC hglrc) {
    using Fn = decltype(&wglMakeCurrent);
    auto fn = arcgl::resolveTyped<Fn>("wglMakeCurrent");
    const BOOL result = fn ? fn(hdc, hglrc) : FALSE;
    if (result) arcgl::profiler().increment(arcgl::Counter::ContextMakeCurrent, 1);
    return result;
}

ARCGL_WGL_API HGLRC WINAPI ARCGL_WGL_FN(wglGetCurrentContext)(VOID) {
    using Fn = decltype(&wglGetCurrentContext);
    auto fn = arcgl::resolveTyped<Fn>("wglGetCurrentContext");
    return fn ? fn() : nullptr;
}

ARCGL_WGL_API HDC WINAPI ARCGL_WGL_FN(wglGetCurrentDC)(VOID) {
    using Fn = decltype(&wglGetCurrentDC);
    auto fn = arcgl::resolveTyped<Fn>("wglGetCurrentDC");
    return fn ? fn() : nullptr;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglShareLists)(HGLRC hglrc1, HGLRC hglrc2) {
    using Fn = decltype(&wglShareLists);
    auto fn = arcgl::resolveTyped<Fn>("wglShareLists");
    return fn ? fn(hglrc1, hglrc2) : FALSE;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglCopyContext)(HGLRC source, HGLRC destination, UINT mask) {
    using Fn = decltype(&wglCopyContext);
    auto fn = arcgl::resolveTyped<Fn>("wglCopyContext");
    return fn ? fn(source, destination, mask) : FALSE;
}

ARCGL_WGL_API int WINAPI ARCGL_WGL_FN(wglChoosePixelFormat)(HDC hdc, const PIXELFORMATDESCRIPTOR* ppfd) {
    using Fn = decltype(&wglChoosePixelFormat);
    auto fn = arcgl::resolveTyped<Fn>("wglChoosePixelFormat");
    return fn ? fn(hdc, ppfd) : 0;
}

ARCGL_WGL_API int WINAPI ARCGL_WGL_FN(wglDescribePixelFormat)(HDC hdc, int ipfd, UINT cjpfd,
                                            LPPIXELFORMATDESCRIPTOR ppfd) {
    using Fn = decltype(&wglDescribePixelFormat);
    auto fn = arcgl::resolveTyped<Fn>("wglDescribePixelFormat");
    return fn ? fn(hdc, ipfd, cjpfd, ppfd) : 0;
}

ARCGL_WGL_API int WINAPI ARCGL_WGL_FN(wglGetPixelFormat)(HDC hdc) {
    using Fn = decltype(&wglGetPixelFormat);
    auto fn = arcgl::resolveTyped<Fn>("wglGetPixelFormat");
    return fn ? fn(hdc) : 0;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglSetPixelFormat)(HDC hdc, int ipfd, const PIXELFORMATDESCRIPTOR* ppfd) {
    using Fn = decltype(&wglSetPixelFormat);
    auto fn = arcgl::resolveTyped<Fn>("wglSetPixelFormat");
    return fn ? fn(hdc, ipfd, ppfd) : FALSE;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglSwapBuffers)(HDC hdc) {
    using Fn = decltype(&wglSwapBuffers);
    auto fn = arcgl::resolveTyped<Fn>("wglSwapBuffers");
    return fn ? fn(hdc) : FALSE;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglSwapLayerBuffers)(HDC hdc, UINT planes) {
    using Fn = decltype(&wglSwapLayerBuffers);
    auto fn = arcgl::resolveTyped<Fn>("wglSwapLayerBuffers");
    return fn ? fn(hdc, planes) : FALSE;
}

ARCGL_WGL_API DWORD WINAPI ARCGL_WGL_FN(wglSwapMultipleBuffers)(UINT count, const WGLSWAP* swaps) {
    using Fn = decltype(&wglSwapMultipleBuffers);
    auto fn = arcgl::resolveTyped<Fn>("wglSwapMultipleBuffers");
    return fn ? fn(count, swaps) : 0;
}

ARCGL_WGL_API HGLRC WINAPI ARCGL_WGL_FN(wglCreateLayerContext)(HDC hdc, int layer_plane) {
    using Fn = decltype(&wglCreateLayerContext);
    auto fn = arcgl::resolveTyped<Fn>("wglCreateLayerContext");
    return fn ? fn(hdc, layer_plane) : nullptr;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglDescribeLayerPlane)(HDC hdc, int pixel_format, int layer_plane, UINT bytes,
                                             LPLAYERPLANEDESCRIPTOR descriptor) {
    using Fn = decltype(&wglDescribeLayerPlane);
    auto fn = arcgl::resolveTyped<Fn>("wglDescribeLayerPlane");
    return fn ? fn(hdc, pixel_format, layer_plane, bytes, descriptor) : FALSE;
}

ARCGL_WGL_API int WINAPI ARCGL_WGL_FN(wglGetLayerPaletteEntries)(HDC hdc, int layer_plane, int start, int count,
                                                COLORREF* entries) {
    using Fn = decltype(&wglGetLayerPaletteEntries);
    auto fn = arcgl::resolveTyped<Fn>("wglGetLayerPaletteEntries");
    return fn ? fn(hdc, layer_plane, start, count, entries) : 0;
}

ARCGL_WGL_API int WINAPI ARCGL_WGL_FN(wglSetLayerPaletteEntries)(HDC hdc, int layer_plane, int start, int count,
                                                const COLORREF* entries) {
    using Fn = decltype(&wglSetLayerPaletteEntries);
    auto fn = arcgl::resolveTyped<Fn>("wglSetLayerPaletteEntries");
    return fn ? fn(hdc, layer_plane, start, count, entries) : 0;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglRealizeLayerPalette)(HDC hdc, int layer_plane, BOOL realize) {
    using Fn = decltype(&wglRealizeLayerPalette);
    auto fn = arcgl::resolveTyped<Fn>("wglRealizeLayerPalette");
    return fn ? fn(hdc, layer_plane, realize) : FALSE;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglUseFontBitmapsA)(HDC hdc, DWORD first, DWORD count, DWORD list_base) {
    using Fn = decltype(&wglUseFontBitmapsA);
    auto fn = arcgl::resolveTyped<Fn>("wglUseFontBitmapsA");
    return fn ? fn(hdc, first, count, list_base) : FALSE;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglUseFontBitmapsW)(HDC hdc, DWORD first, DWORD count, DWORD list_base) {
    using Fn = decltype(&wglUseFontBitmapsW);
    auto fn = arcgl::resolveTyped<Fn>("wglUseFontBitmapsW");
    return fn ? fn(hdc, first, count, list_base) : FALSE;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglUseFontOutlinesA)(HDC hdc, DWORD first, DWORD count, DWORD list_base,
                                           FLOAT deviation, FLOAT extrusion, int format,
                                           LPGLYPHMETRICSFLOAT metrics) {
    using Fn = decltype(&wglUseFontOutlinesA);
    auto fn = arcgl::resolveTyped<Fn>("wglUseFontOutlinesA");
    return fn ? fn(hdc, first, count, list_base, deviation, extrusion, format, metrics) : FALSE;
}

ARCGL_WGL_API BOOL WINAPI ARCGL_WGL_FN(wglUseFontOutlinesW)(HDC hdc, DWORD first, DWORD count, DWORD list_base,
                                           FLOAT deviation, FLOAT extrusion, int format,
                                           LPGLYPHMETRICSFLOAT metrics) {
    using Fn = decltype(&wglUseFontOutlinesW);
    auto fn = arcgl::resolveTyped<Fn>("wglUseFontOutlinesW");
    return fn ? fn(hdc, first, count, list_base, deviation, extrusion, format, metrics) : FALSE;
}

}  // extern "C"
