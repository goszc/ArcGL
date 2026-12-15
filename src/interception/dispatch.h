#pragma once

#include <windows.h>

namespace arcgl {

PROC proxyWglGetProcAddress(LPCSTR name);
PROC proxyWglGetDefaultProcAddress(LPCSTR name);

// Lifecycle-aware WGL forwarding entry points. They forward to the genuine
// System32 implementation and notify ContextDispatchManager only when the
// genuine operation succeeds. Core create/delete/make-current use stable
// System32 exports; extension entry points use the current context's immutable
// dispatch table.
HGLRC APIENTRY proxyWglCreateContext(HDC hdc);
BOOL APIENTRY proxyWglDeleteContext(HGLRC hglrc);
BOOL APIENTRY proxyWglMakeCurrent(HDC hdc, HGLRC hglrc);
HGLRC APIENTRY proxyWglCreateContextAttribsArb(HDC hdc, HGLRC share_context, const int* attribs);
BOOL APIENTRY proxyWglMakeContextCurrentArb(HDC draw_dc, HDC read_dc, HGLRC hglrc);
BOOL APIENTRY proxyWglMakeContextCurrentExt(HDC draw_dc, HDC read_dc, HGLRC hglrc);

}  // namespace arcgl
