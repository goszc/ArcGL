#pragma once

// ArcGL minimal Windows/GL ABI definitions. No third-party GL headers are vendored.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>

namespace arcgl {

using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLint = int;
using GLuint = unsigned int;
using GLsizei = int;
using GLfloat = float;
using GLubyte = unsigned char;
using GLintptr = std::intptr_t;
using GLsizeiptr = std::intptr_t;

inline constexpr GLenum kGlNoError = 0;
inline constexpr GLenum kGlVendor = 0x1F00;
inline constexpr GLenum kGlRenderer = 0x1F01;
inline constexpr GLenum kGlVersion = 0x1F02;
inline constexpr GLenum kGlExtensions = 0x1F03;
inline constexpr GLenum kGlColor = 0x1800;
inline constexpr GLenum kGlDepth = 0x1801;
inline constexpr GLenum kGlStencil = 0x1802;
inline constexpr GLenum kGlDepthStencil = 0x84F9;
inline constexpr GLenum kGlDrawFramebuffer = 0x8CA9;
inline constexpr GLenum kGlReadFramebuffer = 0x8CA8;
inline constexpr GLenum kGlFramebuffer = 0x8D40;
inline constexpr GLenum kGlDrawFramebufferBinding = 0x8CA6;
inline constexpr GLenum kGlReadFramebufferBinding = 0x8CAA;

using PfnGetString = const GLubyte* (APIENTRY*)(GLenum);
using PfnGetIntegerv = void (APIENTRY*)(GLenum, GLint*);
using PfnIsFramebuffer = GLboolean (APIENTRY*)(GLuint);
using PfnBindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
using PfnClearBufferfv = void (APIENTRY*)(GLenum, GLint, const GLfloat*);
using PfnClearBufferiv = void (APIENTRY*)(GLenum, GLint, const GLint*);
using PfnClearBufferfi = void (APIENTRY*)(GLenum, GLint, GLfloat, GLint);
using PfnClearNamedFramebufferfv = void (APIENTRY*)(GLuint, GLenum, GLint, const GLfloat*);
using PfnClearNamedFramebufferiv = void (APIENTRY*)(GLuint, GLenum, GLint, const GLint*);
using PfnClearNamedFramebufferuiv = void (APIENTRY*)(GLuint, GLenum, GLint, const GLuint*);
using PfnClearNamedFramebufferfi = void (APIENTRY*)(GLuint, GLenum, GLint, GLfloat, GLint);
using PfnCheckNamedFramebufferStatus = GLenum (APIENTRY*)(GLuint, GLenum);
using PfnMultiDrawElementsIndirectCount =
    void (APIENTRY*)(GLenum, GLenum, const void*, GLintptr, GLsizei, GLsizei);
using PfnMultiDrawElementsIndirect = void (APIENTRY*)(GLenum, GLenum, const void*, GLsizei, GLsizei);

using RealWglGetProcAddressFn = PROC (APIENTRY*)(LPCSTR);
using RealWglGetDefaultProcAddressFn = PROC (APIENTRY*)(LPCSTR);

using PfnWglCreateContext = HGLRC (APIENTRY*)(HDC);
using PfnWglDeleteContext = BOOL (APIENTRY*)(HGLRC);
using PfnWglMakeCurrent = BOOL (APIENTRY*)(HDC, HGLRC);
using PfnWglCreateContextAttribsArb = HGLRC (APIENTRY*)(HDC, HGLRC, const int*);
using PfnWglMakeContextCurrent = BOOL (APIENTRY*)(HDC, HDC, HGLRC);
using PfnWglGetCurrentContext = HGLRC (APIENTRY*)();

// wglGetProcAddress implementations are permitted to return small sentinel
// values (1, 2, 3, -1) for unsupported functions on some ICDs. Normalize them
// to null before returning or storing a genuine pointer.
inline bool isInvalidProc(PROC proc) {
    const auto value = reinterpret_cast<std::intptr_t>(proc);
    return value == 0 || value == 1 || value == 2 || value == 3 || value == -1;
}

}  // namespace arcgl
