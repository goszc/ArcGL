// ArcGL standalone differential probe for DSA named framebuffer clear semantics.
// Native Win32/WGL x64 C++20; builds with MSVC or MinGW-w64. No third-party code.
//
// Safety: never calls glReadPixels on the window/back buffer and never touches
// application/Voxy textures. All readbacks use texel-safe glGetTextureImage /
// glGetTexImage on native probe-created textures.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_DEPTH_COMPONENT32F
#define GL_DEPTH_COMPONENT32F 0x8CAC
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif
#ifndef GL_DEPTH_STENCIL
#define GL_DEPTH_STENCIL 0x84F9
#endif
#ifndef GL_UNSIGNED_INT_24_8
#define GL_UNSIGNED_INT_24_8 0x84FA
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_DEPTH_STENCIL_ATTACHMENT
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_READ_FRAMEBUFFER_BINDING
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT
#define GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT 0x8CD6
#endif
#ifndef GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT
#define GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT 0x8CD7
#endif
#ifndef GL_FRAMEBUFFER_UNSUPPORTED
#define GL_FRAMEBUFFER_UNSUPPORTED 0x8CDD
#endif
#ifndef GL_DEPTH
#define GL_DEPTH 0x1801
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_RGBA
#define GL_RGBA 0x1908
#endif
#ifndef GL_TEXTURE_2D
#define GL_TEXTURE_2D 0x0DE1
#endif
#ifndef GL_TEXTURE_BINDING_2D
#define GL_TEXTURE_BINDING_2D 0x8069
#endif
#ifndef GL_TEXTURE_MIN_FILTER
#define GL_TEXTURE_MIN_FILTER 0x2801
#endif
#ifndef GL_TEXTURE_MAG_FILTER
#define GL_TEXTURE_MAG_FILTER 0x2800
#endif
#ifndef GL_TEXTURE_WRAP_S
#define GL_TEXTURE_WRAP_S 0x2802
#endif
#ifndef GL_TEXTURE_WRAP_T
#define GL_TEXTURE_WRAP_T 0x2803
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_NEAREST
#define GL_NEAREST 0x2600
#endif
#ifndef GL_SCISSOR_TEST
#define GL_SCISSOR_TEST 0x0C11
#endif
#ifndef GL_SCISSOR_BOX
#define GL_SCISSOR_BOX 0x0C10
#endif
#ifndef GL_DEPTH_WRITEMASK
#define GL_DEPTH_WRITEMASK 0x0B72
#endif
#ifndef GL_STENCIL_WRITEMASK
#define GL_STENCIL_WRITEMASK 0x0B98
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif
#ifndef GL_MAX_COLOR_ATTACHMENTS
#define GL_MAX_COLOR_ATTACHMENTS 0x8CDF
#endif
#ifndef GL_MAX_DRAW_BUFFERS
#define GL_MAX_DRAW_BUFFERS 0x8824
#endif
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821B
#endif
#ifndef GL_MINOR_VERSION
#define GL_MINOR_VERSION 0x821C
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_DEPTH_BUFFER_BIT
#define GL_DEPTH_BUFFER_BIT 0x00000100
#endif
#ifndef GL_STENCIL_INDEX
#define GL_STENCIL_INDEX 0x1901
#endif
#ifndef GL_FLOAT
#define GL_FLOAT 0x1406
#endif
#ifndef GL_UNSIGNED_BYTE
#define GL_UNSIGNED_BYTE 0x1401
#endif
#ifndef GL_NO_ERROR
#define GL_NO_ERROR 0
#endif
#ifndef GL_INVALID_ENUM
#define GL_INVALID_ENUM 0x0500
#endif
#ifndef GL_INVALID_VALUE
#define GL_INVALID_VALUE 0x0501
#endif
#ifndef GL_INVALID_OPERATION
#define GL_INVALID_OPERATION 0x0502
#endif
#ifndef GL_INVALID_FRAMEBUFFER_OPERATION
#define GL_INVALID_FRAMEBUFFER_OPERATION 0x0506
#endif
#ifndef GL_STENCIL
#define GL_STENCIL 0x1802
#endif
#ifndef GL_COLOR
#define GL_COLOR 0x1800
#endif

#ifndef APIENTRY
#define APIENTRY __stdcall
#endif

namespace {

enum class ObjectStyle { DsaImmutable, ClassicMutable };
enum class TargetFormat { D24, D32F, D24S8, RGBA8 };
enum class OpKind { Fv, Iv, Fi };

const char* styleName(ObjectStyle s) {
    return s == ObjectStyle::DsaImmutable ? "dsa_immutable" : "classic_mutable";
}
const char* formatName(TargetFormat f) {
    switch (f) {
        case TargetFormat::D24: return "D24";
        case TargetFormat::D32F: return "D32F";
        case TargetFormat::D24S8: return "D24S8";
        case TargetFormat::RGBA8: return "RGBA8";
    }
    return "unknown";
}
const char* opName(OpKind op) {
    switch (op) {
        case OpKind::Fv: return "fv";
        case OpKind::Iv: return "iv";
        case OpKind::Fi: return "fi";
    }
    return "unknown";
}
const char* opBufferName(OpKind op) {
    switch (op) {
        case OpKind::Fv: return "GL_DEPTH";
        case OpKind::Iv: return "GL_STENCIL";
        case OpKind::Fi: return "GL_DEPTH_STENCIL";
    }
    return "unknown";
}

GLenum formatInternal(TargetFormat f) {
    switch (f) {
        case TargetFormat::D24: return GL_DEPTH_COMPONENT24;
        case TargetFormat::D32F: return GL_DEPTH_COMPONENT32F;
        case TargetFormat::D24S8: return GL_DEPTH24_STENCIL8;
        case TargetFormat::RGBA8: return GL_RGBA8;
    }
    return 0;
}
GLenum formatAttachment(TargetFormat f) {
    switch (f) {
        case TargetFormat::D24:
        case TargetFormat::D32F: return GL_DEPTH_ATTACHMENT;
        case TargetFormat::D24S8: return GL_DEPTH_STENCIL_ATTACHMENT;
        case TargetFormat::RGBA8: return GL_COLOR_ATTACHMENT0;
    }
    return 0;
}

struct Api {
    GLenum (APIENTRY* GetError)() = nullptr;
    void (APIENTRY* GetIntegerv)(GLenum, GLint*) = nullptr;
    void (APIENTRY* GetBooleanv)(GLenum, GLboolean*) = nullptr;
    GLboolean (APIENTRY* IsEnabled)(GLenum) = nullptr;
    const GLubyte* (APIENTRY* GetString)(GLenum) = nullptr;
    void (APIENTRY* Enable)(GLenum) = nullptr;
    void (APIENTRY* Disable)(GLenum) = nullptr;
    void (APIENTRY* Scissor)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* DepthMask)(GLboolean) = nullptr;
    void (APIENTRY* Finish)() = nullptr;
    void (APIENTRY* BindTexture)(GLenum, GLuint) = nullptr;
    void (APIENTRY* GenTextures)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
    void (APIENTRY* TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    void (APIENTRY* GetTexImage)(GLenum, GLint, GLenum, GLenum, void*) = nullptr;
    void (APIENTRY* GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindFramebuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY* FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    void (APIENTRY* FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint) = nullptr;
    GLenum (APIENTRY* CheckFramebufferStatus)(GLenum) = nullptr;
    void (APIENTRY* DrawBuffers)(GLsizei, const GLenum*) = nullptr;
    void (APIENTRY* ClearBufferfv)(GLenum, GLint, const GLfloat*) = nullptr;
    void (APIENTRY* ClearBufferiv)(GLenum, GLint, const GLint*) = nullptr;
    void (APIENTRY* ClearBufferfi)(GLenum, GLint, GLfloat, GLint) = nullptr;
    GLboolean (APIENTRY* IsFramebuffer)(GLuint) = nullptr;
    void (APIENTRY* GenRenderbuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteRenderbuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindRenderbuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY* RenderbufferStorageMultisample)(GLenum, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) = nullptr;
    // DSA 4.5
    void (APIENTRY* CreateTextures)(GLenum, GLsizei, GLuint*) = nullptr;
    void (APIENTRY* TextureStorage2D)(GLuint, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* TextureParameteri)(GLuint, GLenum, GLint) = nullptr;
    void (APIENTRY* GetTextureImage)(GLuint, GLint, GLenum, GLenum, GLsizei, void*) = nullptr;
    void (APIENTRY* CreateFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* NamedFramebufferTexture)(GLuint, GLenum, GLuint, GLint) = nullptr;
    void (APIENTRY* NamedFramebufferRenderbuffer)(GLuint, GLenum, GLenum, GLuint) = nullptr;
    void (APIENTRY* NamedFramebufferDrawBuffers)(GLuint, GLsizei, const GLenum*) = nullptr;
    GLenum (APIENTRY* CheckNamedFramebufferStatus)(GLuint, GLenum) = nullptr;
    void (APIENTRY* ClearNamedFramebufferfv)(GLuint, GLenum, GLint, const GLfloat*) = nullptr;
    void (APIENTRY* ClearNamedFramebufferiv)(GLuint, GLenum, GLint, const GLint*) = nullptr;
    void (APIENTRY* ClearNamedFramebufferfi)(GLuint, GLenum, GLint, GLfloat, GLint) = nullptr;
    void (APIENTRY* CreateRenderbuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* NamedRenderbufferStorage)(GLuint, GLenum, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* NamedRenderbufferStorageMultisample)(GLuint, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
};

template <typename T>
T loadAny(HMODULE glModule, const char* name) {
    PROC proc = wglGetProcAddress(name);
    const auto value = reinterpret_cast<intptr_t>(proc);
    if (proc != nullptr && value != 1 && value != 2 && value != 3 && value != -1) {
        return reinterpret_cast<T>(proc);
    }
    return reinterpret_cast<T>(GetProcAddress(glModule, name));
}

bool loadApi(Api& api, HMODULE glModule) {
#define ARCGL_LOAD(field, procName) api.field = loadAny<decltype(api.field)>(glModule, procName)
    ARCGL_LOAD(GetError, "glGetError");
    ARCGL_LOAD(GetIntegerv, "glGetIntegerv");
    ARCGL_LOAD(GetBooleanv, "glGetBooleanv");
    ARCGL_LOAD(IsEnabled, "glIsEnabled");
    ARCGL_LOAD(GetString, "glGetString");
    ARCGL_LOAD(Enable, "glEnable");
    ARCGL_LOAD(Disable, "glDisable");
    ARCGL_LOAD(Scissor, "glScissor");
    ARCGL_LOAD(DepthMask, "glDepthMask");
    ARCGL_LOAD(Finish, "glFinish");
    ARCGL_LOAD(BindTexture, "glBindTexture");
    ARCGL_LOAD(GenTextures, "glGenTextures");
    ARCGL_LOAD(DeleteTextures, "glDeleteTextures");
    ARCGL_LOAD(TexImage2D, "glTexImage2D");
    ARCGL_LOAD(TexParameteri, "glTexParameteri");
    ARCGL_LOAD(GetTexImage, "glGetTexImage");
    ARCGL_LOAD(GenFramebuffers, "glGenFramebuffers");
    ARCGL_LOAD(DeleteFramebuffers, "glDeleteFramebuffers");
    ARCGL_LOAD(BindFramebuffer, "glBindFramebuffer");
    ARCGL_LOAD(FramebufferTexture2D, "glFramebufferTexture2D");
    ARCGL_LOAD(FramebufferRenderbuffer, "glFramebufferRenderbuffer");
    ARCGL_LOAD(CheckFramebufferStatus, "glCheckFramebufferStatus");
    ARCGL_LOAD(DrawBuffers, "glDrawBuffers");
    ARCGL_LOAD(ClearBufferfv, "glClearBufferfv");
    ARCGL_LOAD(ClearBufferiv, "glClearBufferiv");
    ARCGL_LOAD(ClearBufferfi, "glClearBufferfi");
    ARCGL_LOAD(IsFramebuffer, "glIsFramebuffer");
    ARCGL_LOAD(GenRenderbuffers, "glGenRenderbuffers");
    ARCGL_LOAD(DeleteRenderbuffers, "glDeleteRenderbuffers");
    ARCGL_LOAD(BindRenderbuffer, "glBindRenderbuffer");
    ARCGL_LOAD(RenderbufferStorageMultisample, "glRenderbufferStorageMultisample");
    ARCGL_LOAD(BlitFramebuffer, "glBlitFramebuffer");
    ARCGL_LOAD(CreateTextures, "glCreateTextures");
    ARCGL_LOAD(TextureStorage2D, "glTextureStorage2D");
    ARCGL_LOAD(TextureParameteri, "glTextureParameteri");
    ARCGL_LOAD(GetTextureImage, "glGetTextureImage");
    ARCGL_LOAD(CreateFramebuffers, "glCreateFramebuffers");
    ARCGL_LOAD(NamedFramebufferTexture, "glNamedFramebufferTexture");
    ARCGL_LOAD(NamedFramebufferRenderbuffer, "glNamedFramebufferRenderbuffer");
    ARCGL_LOAD(NamedFramebufferDrawBuffers, "glNamedFramebufferDrawBuffers");
    ARCGL_LOAD(CheckNamedFramebufferStatus, "glCheckNamedFramebufferStatus");
    ARCGL_LOAD(ClearNamedFramebufferfv, "glClearNamedFramebufferfv");
    ARCGL_LOAD(ClearNamedFramebufferiv, "glClearNamedFramebufferiv");
    ARCGL_LOAD(ClearNamedFramebufferfi, "glClearNamedFramebufferfi");
    ARCGL_LOAD(CreateRenderbuffers, "glCreateRenderbuffers");
    ARCGL_LOAD(NamedRenderbufferStorage, "glNamedRenderbufferStorage");
    ARCGL_LOAD(NamedRenderbufferStorageMultisample, "glNamedRenderbufferStorageMultisample");
#undef ARCGL_LOAD
    return api.GetError && api.GetIntegerv && api.GetString && api.Enable && api.Disable && api.Finish &&
           api.GenTextures && api.DeleteTextures && api.BindTexture && api.TexImage2D && api.TexParameteri &&
           api.GetTexImage && api.CreateTextures && api.TextureStorage2D && api.TextureParameteri &&
           api.GetTextureImage && api.CreateFramebuffers && api.DeleteFramebuffers && api.NamedFramebufferTexture &&
           api.NamedFramebufferDrawBuffers && api.CheckNamedFramebufferStatus && api.ClearNamedFramebufferfv &&
           api.ClearNamedFramebufferiv && api.ClearNamedFramebufferfi && api.ClearBufferfv &&
           api.ClearBufferiv && api.ClearBufferfi && api.BindFramebuffer && api.IsFramebuffer;
}

std::string glString(const Api& api, GLenum name) {
    const GLubyte* value = api.GetString(name);
    return value ? reinterpret_cast<const char*>(value) : "<null>";
}

std::vector<GLenum> captureErrors(const Api& api, size_t limit = 16) {
    std::vector<GLenum> out;
    for (size_t i = 0; i < limit; ++i) {
        const GLenum err = api.GetError();
        if (err == GL_NO_ERROR) break;
        out.push_back(err);
    }
    return out;
}

void drainErrors(const Api& api) { (void)captureErrors(api, 64); }

// ---------------------------------------------------------------------------
// Minimal JSON helpers
// ---------------------------------------------------------------------------
std::string jsonString(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (char c : value) {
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

std::string formatFloat(float v) {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os.precision(6);
    os << v;
    return os.str();
}

struct JsonObject {
    std::ostringstream os;
    bool first = true;
    JsonObject& raw(const std::string& key, const std::string& rawJson) {
        if (!first) os << ", ";
        first = false;
        os << "\"" << key << "\": " << rawJson;
        return *this;
    }
    JsonObject& str(const std::string& key, const std::string& value) {
        return raw(key, "\"" + jsonString(value) + "\"");
    }
    JsonObject& num(const std::string& key, long long value) {
        return raw(key, std::to_string(value));
    }
    JsonObject& unum(const std::string& key, unsigned long long value) {
        return raw(key, std::to_string(value));
    }
    JsonObject& real(const std::string& key, float value) {
        return raw(key, formatFloat(value));
    }
    JsonObject& boolean(const std::string& key, bool value) {
        return raw(key, value ? "true" : "false");
    }
    JsonObject& null(const std::string& key) { return raw(key, "null"); }
    std::string done() const { return "{" + os.str() + "}"; }
};

std::string errorsJson(const std::vector<GLenum>& errors) {
    std::ostringstream os;
    os << "[";
    for (size_t i = 0; i < errors.size(); ++i) {
        if (i != 0) os << ", ";
        os << errors[i];
    }
    os << "]";
    return os.str();
}

std::string errorsText(const std::vector<GLenum>& errors) {
    if (errors.empty()) return "none";
    std::ostringstream os;
    for (size_t i = 0; i < errors.size(); ++i) {
        if (i != 0) os << ",";
        os << errors[i];
    }
    return os.str();
}

// ---------------------------------------------------------------------------
// Window / context
// ---------------------------------------------------------------------------
struct Context {
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    HMODULE glModule = nullptr;
};

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool createContext(Context& ctx, int requestedMajor, int requestedMinor) {
    WNDCLASSW wc{};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ArcGLSemanticsProbeWindow";
    RegisterClassW(&wc);

    // Created without WS_VISIBLE: never shown, never a foreground window.
    ctx.window = CreateWindowExW(0, wc.lpszClassName, L"ArcGL semantics probe", WS_OVERLAPPEDWINDOW,
                                 0, 0, 96, 96, nullptr, nullptr, wc.hInstance, nullptr);
    if (!ctx.window) {
        std::fprintf(stderr, "CreateWindowExW failed: %lu\n", GetLastError());
        return false;
    }
    ctx.dc = GetDC(ctx.window);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    const int format = ChoosePixelFormat(ctx.dc, &pfd);
    if (format == 0 || !SetPixelFormat(ctx.dc, format, &pfd)) {
        std::fprintf(stderr, "SetPixelFormat failed: %lu\n", GetLastError());
        return false;
    }
    ctx.rc = wglCreateContext(ctx.dc);
    if (!ctx.rc || !wglMakeCurrent(ctx.dc, ctx.rc)) {
        std::fprintf(stderr, "wglCreateContext/wglMakeCurrent failed: %lu\n", GetLastError());
        return false;
    }
    ctx.glModule = LoadLibraryExW(L"C:\\Windows\\System32\\opengl32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

    auto createAttribs = reinterpret_cast<HGLRC(APIENTRY*)(HDC, HGLRC, const int*)>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    if (createAttribs && requestedMajor > 0) {
        const int attribs[] = {
            0x2091, requestedMajor,  // WGL_CONTEXT_MAJOR_VERSION_ARB
            0x2092, requestedMinor,  // WGL_CONTEXT_MINOR_VERSION_ARB
            0x9126, 0x00000001,      // WGL_CONTEXT_PROFILE_MASK_ARB, CORE_PROFILE_BIT
            0
        };
        HGLRC core = createAttribs(ctx.dc, nullptr, attribs);
        if (core) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(ctx.rc);
            ctx.rc = core;
            if (!wglMakeCurrent(ctx.dc, core)) {
                std::fprintf(stderr, "wglMakeCurrent(core) failed: %lu\n", GetLastError());
                return false;
            }
        }
    }
    return true;
}

void destroyContext(Context& ctx) {
    if (ctx.rc) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(ctx.rc);
        ctx.rc = nullptr;
    }
    if (ctx.dc) {
        ReleaseDC(ctx.window, ctx.dc);
        ctx.dc = nullptr;
    }
    if (ctx.window) {
        DestroyWindow(ctx.window);
        ctx.window = nullptr;
    }
    if (ctx.glModule) {
        FreeLibrary(ctx.glModule);
        ctx.glModule = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Targets, textures, readbacks
// ---------------------------------------------------------------------------
struct Target {
    ObjectStyle style = ObjectStyle::DsaImmutable;
    TargetFormat format = TargetFormat::D24;
    int width = 0;
    int height = 0;
    GLuint tex = 0;
    GLuint fbo = 0;
    GLenum status = 0;
    bool complete = false;
};

const char* framebufferStatusName(GLenum status) {
    switch (status) {
        case GL_FRAMEBUFFER_COMPLETE: return "COMPLETE";
        case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT: return "INCOMPLETE_ATTACHMENT";
        case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT: return "INCOMPLETE_MISSING_ATTACHMENT";
        case GL_FRAMEBUFFER_UNSUPPORTED: return "UNSUPPORTED";
        default: return "OTHER";
    }
}

bool createTarget(const Api& api, ObjectStyle style, TargetFormat fmt, int width, int height, Target& t,
                  std::string& failure) {
    t = {};
    t.style = style;
    t.format = fmt;
    t.width = width;
    t.height = height;
    drainErrors(api);

    if (style == ObjectStyle::DsaImmutable) {
        api.CreateTextures(GL_TEXTURE_2D, 1, &t.tex);
        api.TextureParameteri(t.tex, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        api.TextureParameteri(t.tex, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        api.TextureParameteri(t.tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        api.TextureParameteri(t.tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        api.TextureStorage2D(t.tex, 1, formatInternal(fmt), width, height);
        api.CreateFramebuffers(1, &t.fbo);
        api.NamedFramebufferTexture(t.fbo, formatAttachment(fmt), t.tex, 0);
        if (fmt == TargetFormat::RGBA8) {
            const GLenum drawBuffer = GL_COLOR_ATTACHMENT0;
            api.NamedFramebufferDrawBuffers(t.fbo, 1, &drawBuffer);
        } else {
            api.NamedFramebufferDrawBuffers(t.fbo, 0, nullptr);
        }
        t.status = api.CheckNamedFramebufferStatus(t.fbo, GL_FRAMEBUFFER);
    } else {
        GLint previousTexture = 0;
        GLint previousDraw = 0;
        api.GetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        api.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);

        api.GenTextures(1, &t.tex);
        api.BindTexture(GL_TEXTURE_2D, t.tex);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        GLenum texFormat = GL_DEPTH_COMPONENT;
        GLenum texType = GL_FLOAT;
        if (fmt == TargetFormat::D24S8) {
            texFormat = GL_DEPTH_STENCIL;
            texType = GL_UNSIGNED_INT_24_8;
        } else if (fmt == TargetFormat::RGBA8) {
            texFormat = GL_RGBA;
            texType = GL_UNSIGNED_BYTE;
        }
        api.TexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(formatInternal(fmt)), width, height, 0, texFormat,
                       texType, nullptr);
        api.GenFramebuffers(1, &t.fbo);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, t.fbo);
        api.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, formatAttachment(fmt), GL_TEXTURE_2D, t.tex, 0);
        if (fmt == TargetFormat::RGBA8) {
            const GLenum drawBuffer = GL_COLOR_ATTACHMENT0;
            api.DrawBuffers(1, &drawBuffer);
        } else {
            api.DrawBuffers(0, nullptr);
        }
        t.status = api.CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDraw));
        api.BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
    }
    const std::vector<GLenum> errors = captureErrors(api);
    t.complete = (t.status == GL_FRAMEBUFFER_COMPLETE) && errors.empty();
    if (!t.complete) {
        std::ostringstream os;
        os << "status=" << t.status << "(" << framebufferStatusName(t.status) << ") errors="
           << errorsText(errors);
        failure = os.str();
    }
    return t.complete;
}

void destroyTarget(const Api& api, Target& t) {
    if (t.fbo != 0) api.DeleteFramebuffers(1, &t.fbo);
    if (t.tex != 0) api.DeleteTextures(1, &t.tex);
    t = {};
}

bool readbackTexture(const Api& api, const Target& t, GLenum format, GLenum type, void* data, size_t bytes,
                     std::vector<GLenum>& errors) {
    if (t.style == ObjectStyle::DsaImmutable) {
        api.GetTextureImage(t.tex, 0, format, type, static_cast<GLsizei>(bytes), data);
    } else {
        GLint previous = 0;
        api.GetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
        api.BindTexture(GL_TEXTURE_2D, t.tex);
        api.GetTexImage(GL_TEXTURE_2D, 0, format, type, data);
        api.BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
    }
    errors = captureErrors(api);
    return errors.empty();
}

bool readDepth(const Api& api, const Target& t, std::vector<float>& values, std::vector<GLenum>& errors) {
    values.assign(static_cast<size_t>(t.width) * static_cast<size_t>(t.height), -42.0f);
    return readbackTexture(api, t, GL_DEPTH_COMPONENT, GL_FLOAT, values.data(), values.size() * sizeof(float),
                           errors);
}

bool readStencil(const Api& api, const Target& t, std::vector<std::uint8_t>& values,
                 std::vector<GLenum>& errors) {
    values.assign(static_cast<size_t>(t.width) * static_cast<size_t>(t.height), 0xEE);
    return readbackTexture(api, t, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, values.data(), values.size(), errors);
}

bool readColor(const Api& api, const Target& t, std::vector<std::uint8_t>& values,
               std::vector<GLenum>& errors) {
    values.assign(static_cast<size_t>(t.width) * static_cast<size_t>(t.height) * 4u, 0xEE);
    return readbackTexture(api, t, GL_RGBA, GL_UNSIGNED_BYTE, values.data(), values.size(), errors);
}

struct ValueStats {
    bool valid = false;
    size_t total = 0;
    size_t atPrefill = 0;
    size_t atTarget = 0;
    size_t other = 0;
    float minValue = 0.0f;
    float maxValue = 0.0f;
};

ValueStats classifyFloats(const std::vector<float>& values, float prefill, float target) {
    ValueStats s;
    if (values.empty()) return s;
    s.valid = true;
    s.total = values.size();
    s.minValue = values.front();
    s.maxValue = values.front();
    for (float v : values) {
        if (std::fabs(v - prefill) < 1e-4f) {
            ++s.atPrefill;
        } else if (std::fabs(v - target) < 1e-4f) {
            ++s.atTarget;
        } else {
            ++s.other;
        }
        s.minValue = std::min(s.minValue, v);
        s.maxValue = std::max(s.maxValue, v);
    }
    return s;
}

ValueStats classifyBytes(const std::vector<std::uint8_t>& values, int prefill, int target) {
    ValueStats s;
    if (values.empty()) return s;
    s.valid = true;
    s.total = values.size();
    s.minValue = static_cast<float>(values.front());
    s.maxValue = static_cast<float>(values.front());
    for (std::uint8_t raw : values) {
        const int v = static_cast<int>(raw);
        if (v == prefill) {
            ++s.atPrefill;
        } else if (v == target) {
            ++s.atTarget;
        } else {
            ++s.other;
        }
        s.minValue = std::min(s.minValue, static_cast<float>(v));
        s.maxValue = std::max(s.maxValue, static_cast<float>(v));
    }
    return s;
}

std::string statsJson(const ValueStats& s) {
    JsonObject o;
    o.boolean("valid", s.valid);
    o.unum("total", s.total);
    o.unum("atPrefill", s.atPrefill);
    o.unum("atTarget", s.atTarget);
    o.unum("other", s.other);
    o.real("min", s.minValue);
    o.real("max", s.maxValue);
    return o.done();
}

// ---------------------------------------------------------------------------
// Probe state and case emission
// ---------------------------------------------------------------------------
struct Probe {
    explicit Probe(Api& api_) : api(api_) {}
    Api& api;
    std::string vendor;
    std::string renderer;
    std::string version;
    int requestedMajor = 4;
    int requestedMinor = 6;
    int actualMajor = 0;
    int actualMinor = 0;
    GLint maxSamples = 1;
    GLint maxDrawBuffers = 0;
    GLint maxColorAttachments = 0;
    Target otherDraw;
    Target otherRead;
    std::vector<std::string> cases;
    int total = 0;
    int conformant = 0;
    int divergent = 0;
    int skipped = 0;
    int setupErrors = 0;
    std::map<std::string, std::map<std::string, int>> categoryCounts;

    void addCase(const std::string& category, const std::string& status, const std::string& json) {
        ++total;
        categoryCounts[category][status] += 1;
        if (status == "PASS") ++conformant;
        else if (status == "DIVERGENT") ++divergent;
        else if (status == "SKIPPED") ++skipped;
        else ++setupErrors;
        cases.push_back(json);
    }

    void emitJson(const std::string& category, const std::string& status, JsonObject& obj) {
        obj.str("category", category);
        obj.str("status", status);
        addCase(category, status, obj.done());
    }

    void emitSkipped(const std::string& category, const std::string& id, const std::string& op,
                     const std::string& style, const std::string& format, int width, int height,
                     const std::string& reason) {
        JsonObject o;
        o.str("id", id).str("op", op).str("objectStyle", style).str("format", format);
        o.num("width", width).num("height", height);
        o.boolean("driverDefect", false).str("summary", reason).str("reason", reason);
        emitJson(category, "SKIPPED", o);
    }

    void emitSetupError(const std::string& category, const std::string& id, const std::string& op,
                        const std::string& style, const std::string& format, int width, int height,
                        const std::string& reason) {
        JsonObject o;
        o.str("id", id).str("op", op).str("objectStyle", style).str("format", format);
        o.num("width", width).num("height", height);
        o.boolean("driverDefect", false).str("summary", reason).str("reason", reason);
        emitJson(category, "SETUP_ERROR", o);
    }
};

void setBindings(const Api& api, GLuint draw, GLuint read) {
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, read);
}

void getBindings(const Api& api, GLint& draw, GLint& read) {
    api.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    api.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
}

struct BindingExpectation {
    GLuint draw = 0;
    GLuint read = 0;
    const char* name = "unbound_default";
};

BindingExpectation bindingExpectation(const Probe& p, const Target& target, const std::string& binding) {
    BindingExpectation b;
    if (binding == "unbound_default") {
        b.draw = 0;
        b.read = 0;
        b.name = "unbound_default";
    } else if (binding == "unbound_other") {
        b.draw = p.otherDraw.fbo;
        b.read = p.otherRead.fbo;
        b.name = "unbound_other";
    } else {
        b.draw = target.fbo;
        b.read = p.otherRead.fbo;
        b.name = "bound";
    }
    return b;
}

struct OpReadResult {
    bool ok = false;
    bool depthChecked = false;
    bool stencilChecked = false;
    ValueStats depth;
    ValueStats stencil;
    std::string error;
};

OpReadResult readForOp(const Probe& p, const Target& target, OpKind op, float prefillDepth, float targetDepth,
                       int prefillStencil, int targetStencil) {
    OpReadResult r;
    const Api& api = p.api;
    std::vector<GLenum> errors;
    if (op == OpKind::Fv || op == OpKind::Fi) {
        std::vector<float> depth;
        if (!readDepth(api, target, depth, errors)) {
            r.error = "depth readback errors=" + errorsText(errors);
            return r;
        }
        r.depth = classifyFloats(depth, prefillDepth, targetDepth);
        r.depthChecked = true;
    }
    if (op == OpKind::Iv || op == OpKind::Fi) {
        std::vector<std::uint8_t> stencil;
        if (!readStencil(api, target, stencil, errors)) {
            r.error = "stencil readback errors=" + errorsText(errors);
            return r;
        }
        r.stencil = classifyBytes(stencil, prefillStencil, targetStencil);
        r.stencilChecked = true;
    }
    r.ok = true;
    return r;
}

bool opReadMatches(const OpReadResult& r, OpKind op, bool targetPhase) {
    if (!r.ok) return false;
    if ((op == OpKind::Fv || op == OpKind::Fi) && r.depthChecked) {
        const ValueStats& d = r.depth;
        if (targetPhase ? d.atTarget != d.total : d.atPrefill != d.total) return false;
    }
    if ((op == OpKind::Iv || op == OpKind::Fi) && r.stencilChecked) {
        const ValueStats& s = r.stencil;
        if (targetPhase ? s.atTarget != s.total : s.atPrefill != s.total) return false;
    }
    return true;
}

struct OpValues {
    float prefillDepth = 0.25f;
    float targetDepth = 1.0f;
    int prefillStencil = 0;
    int targetStencil = 0;
};

OpValues opValues(OpKind op) {
    OpValues v;
    if (op == OpKind::Fi) v.targetStencil = 7;
    if (op == OpKind::Iv) v.targetStencil = 5;
    return v;
}

void prefillBound(const Api& api, const Target& target, OpKind op, GLuint restoreDraw, float depthValue,
                  int stencilValue, std::vector<GLenum>& errors) {
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    if (op == OpKind::Fv) {
        const GLfloat v = depthValue;
        api.ClearBufferfv(GL_DEPTH, 0, &v);
    } else if (op == OpKind::Iv) {
        const GLint v = stencilValue;
        api.ClearBufferiv(GL_STENCIL, 0, &v);
    } else {
        const GLfloat d = depthValue;
        const GLint s = stencilValue;
        api.ClearBufferfi(GL_DEPTH_STENCIL, 0, d, s);
    }
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, restoreDraw);
    api.Finish();
    errors = captureErrors(api);
}

void referenceBoundClear(const Api& api, const Target& target, OpKind op, GLuint restoreDraw,
                         const OpValues& values, std::vector<GLenum>& errors) {
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    if (op == OpKind::Fv) {
        const GLfloat v = values.targetDepth;
        api.ClearBufferfv(GL_DEPTH, 0, &v);
    } else if (op == OpKind::Iv) {
        const GLint v = values.targetStencil;
        api.ClearBufferiv(GL_STENCIL, 0, &v);
    } else {
        api.ClearBufferfi(GL_DEPTH_STENCIL, 0, values.targetDepth, values.targetStencil);
    }
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, restoreDraw);
    api.Finish();
    errors = captureErrors(api);
}

void namedClear(const Api& api, GLuint framebuffer, OpKind op, const OpValues& values) {
    if (op == OpKind::Fv) {
        const GLfloat v = values.targetDepth;
        api.ClearNamedFramebufferfv(framebuffer, GL_DEPTH, 0, &v);
    } else if (op == OpKind::Iv) {
        const GLint v = values.targetStencil;
        api.ClearNamedFramebufferiv(framebuffer, GL_STENCIL, 0, &v);
    } else {
        api.ClearNamedFramebufferfi(framebuffer, GL_DEPTH_STENCIL, 0, values.targetDepth, values.targetStencil);
    }
}

// ---------------------------------------------------------------------------
// Case group 1: depth/iv/fi target matrix (DSA vs classic, sizes, bindings)
// ---------------------------------------------------------------------------
void runDepthOpCase(Probe& p, const Target& target, OpKind op, const std::string& binding) {
    const Api& api = p.api;
    const std::string category = std::string("depth_") + opName(op) + "_matrix";
    const std::string id = std::string("depth_") + opName(op) + "_" + formatName(target.format) + "_" +
                           styleName(target.style) + "_" + std::to_string(target.width) + "x" +
                           std::to_string(target.height) + "_" + binding;
    const BindingExpectation exp = bindingExpectation(p, target, binding);
    const OpValues values = opValues(op);
    const int prefillStencil = 0;

    auto emitSetup = [&](const std::string& reason) {
        p.emitSetupError(category, id, opName(op), styleName(target.style), formatName(target.format),
                         target.width, target.height, reason);
    };

    setBindings(api, exp.draw, exp.read);
    drainErrors(api);

    // 1. Prefill via bound non-DSA path and verify.
    std::vector<GLenum> prefillErrors;
    prefillBound(api, target, op, exp.draw, values.prefillDepth, prefillStencil, prefillErrors);
    if (!prefillErrors.empty()) {
        emitSetup("prefill errors=" + errorsText(prefillErrors));
        return;
    }
    OpReadResult prefillRead =
        readForOp(p, target, op, values.prefillDepth, values.targetDepth, prefillStencil, values.targetStencil);
    if (!prefillRead.ok || !opReadMatches(prefillRead, op, false)) {
        emitSetup("prefill verification failed: " +
                  (prefillRead.ok ? std::string("samples not at prefill value") : prefillRead.error));
        return;
    }

    // 2. Reference control: bind target + glClearBuffer* + restore draw.
    GLint refDraw = -1;
    GLint refRead = -1;
    std::vector<GLenum> referenceErrors;
    referenceBoundClear(api, target, op, exp.draw, values, referenceErrors);
    getBindings(api, refDraw, refRead);
    if (!referenceErrors.empty() || static_cast<GLuint>(refDraw) != exp.draw ||
        static_cast<GLuint>(refRead) != exp.read) {
        emitSetup("reference control failed errors=" + errorsText(referenceErrors) + " drawAfter=" +
                  std::to_string(refDraw) + " readAfter=" + std::to_string(refRead));
        return;
    }
    OpReadResult referenceRead =
        readForOp(p, target, op, values.prefillDepth, values.targetDepth, prefillStencil, values.targetStencil);
    if (!referenceRead.ok || !opReadMatches(referenceRead, op, true)) {
        emitSetup("reference control readback mismatch: " +
                  (referenceRead.ok ? std::string("samples not at target value") : referenceRead.error));
        return;
    }

    // 3. Re-prefill and verify isolation.
    setBindings(api, exp.draw, exp.read);
    std::vector<GLenum> reprefillErrors;
    prefillBound(api, target, op, exp.draw, values.prefillDepth, prefillStencil, reprefillErrors);
    if (!reprefillErrors.empty()) {
        emitSetup("re-prefill errors=" + errorsText(reprefillErrors));
        return;
    }
    OpReadResult reprefillRead =
        readForOp(p, target, op, values.prefillDepth, values.targetDepth, prefillStencil, values.targetStencil);
    if (!reprefillRead.ok || !opReadMatches(reprefillRead, op, false)) {
        emitSetup("re-prefill verification failed");
        return;
    }

    // 4. Named clear on target while expected draw/read bindings are active.
    setBindings(api, exp.draw, exp.read);
    drainErrors(api);
    namedClear(api, target.fbo, op, values);
    api.Finish();
    const std::vector<GLenum> namedErrors = captureErrors(api);
    GLint drawAfter = -1;
    GLint readAfter = -1;
    getBindings(api, drawAfter, readAfter);
    const bool bindingsPreserved =
        static_cast<GLuint>(drawAfter) == exp.draw && static_cast<GLuint>(readAfter) == exp.read;

    OpReadResult namedRead =
        readForOp(p, target, op, values.prefillDepth, values.targetDepth, prefillStencil, values.targetStencil);
    const bool namedMatchesTarget = namedRead.ok && opReadMatches(namedRead, op, true);
    const bool namedUnchanged = namedRead.ok && opReadMatches(namedRead, op, false);
    const bool errorsOk = namedErrors.empty();
    const bool pass = errorsOk && bindingsPreserved && namedMatchesTarget;
    const bool silentNoOp = errorsOk && bindingsPreserved && namedRead.ok && namedUnchanged && !namedMatchesTarget;
    std::string status = pass ? "PASS" : (namedRead.ok ? "DIVERGENT" : "SETUP_ERROR");

    std::ostringstream summary;
    if (pass) {
        summary << "named " << opName(op) << " matched reference: target value written to all samples, no GL error, bindings preserved";
    } else if (silentNoOp) {
        summary << "named " << opName(op) << " returned no GL error and preserved bindings but left samples at prefill value (silent no-op)";
    } else {
        summary << "named " << opName(op) << " diverged: errors=" << errorsText(namedErrors)
                << " bindingsPreserved=" << (bindingsPreserved ? "true" : "false")
                << " targetWritten=" << (namedMatchesTarget ? "true" : "false")
                << (namedRead.ok ? "" : (" readbackError=" + namedRead.error).c_str());
    }

    JsonObject o;
    o.str("id", id).str("op", opName(op)).str("buffer", opBufferName(op));
    o.str("objectStyle", styleName(target.style)).str("format", formatName(target.format));
    o.num("width", target.width).num("height", target.height).str("binding", binding);
    o.boolean("driverDefect", !pass);
    o.str("summary", summary.str());
    {
        JsonObject expected;
        expected.raw("errors", "[]").num("firstError", 0);
        expected.num("drawBinding", exp.draw).num("readBinding", exp.read);
        if (op == OpKind::Fv || op == OpKind::Fi) expected.real("depthTarget", values.targetDepth);
        if (op == OpKind::Iv || op == OpKind::Fi) expected.num("stencilTarget", values.targetStencil);
        o.raw("expected", expected.done());
    }
    {
        JsonObject named;
        named.raw("errors", errorsJson(namedErrors));
        named.num("firstError", namedErrors.empty() ? 0 : static_cast<long long>(namedErrors.front()));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved).boolean("readbackOk", namedRead.ok);
        if (namedRead.depthChecked) named.raw("depth", statsJson(namedRead.depth));
        if (namedRead.stencilChecked) named.raw("stencil", statsJson(namedRead.stencil));
        o.raw("named", named.done());
    }
    {
        JsonObject ref;
        ref.raw("errors", errorsJson(referenceErrors));
        ref.num("firstError", referenceErrors.empty() ? 0 : static_cast<long long>(referenceErrors.front()));
        ref.boolean("readbackOk", referenceRead.ok);
        if (referenceRead.depthChecked) ref.raw("depth", statsJson(referenceRead.depth));
        if (referenceRead.stencilChecked) ref.raw("stencil", statsJson(referenceRead.stencil));
        o.raw("reference", ref.done());
    }
    p.emitJson(category, status, o);
}

void runDepthMatrix(Probe& p) {
    const Api& api = p.api;
    const TargetFormat formats[] = {TargetFormat::D24, TargetFormat::D32F, TargetFormat::D24S8};
    const ObjectStyle styles[] = {ObjectStyle::DsaImmutable, ObjectStyle::ClassicMutable};
    const int sizes[][2] = {{64, 64}, {1024, 1024}, {1920, 1080}};
    const char* bindings[] = {"unbound_default", "unbound_other", "bound"};

    for (TargetFormat fmt : formats) {
        for (ObjectStyle style : styles) {
            for (const auto& size : sizes) {
                const int w = size[0];
                const int h = size[1];
                Target target;
                std::string failure;
                if (!createTarget(api, style, fmt, w, h, target, failure)) {
                    std::string reason = "target creation failed: " + failure;
                    for (const char* binding : bindings) {
                        p.emitSkipped(std::string("depth_fv_matrix"), "depth_fv_" + std::string(formatName(fmt)) +
                                          "_" + styleName(style) + "_" + std::to_string(w) + "x" +
                                          std::to_string(h) + "_" + binding,
                                      "fv", styleName(style), formatName(fmt), w, h, reason);
                        if (fmt == TargetFormat::D24S8) {
                            p.emitSkipped("depth_iv_matrix",
                                          "depth_iv_" + std::string(formatName(fmt)) + "_" + styleName(style) +
                                              "_" + std::to_string(w) + "x" + std::to_string(h) + "_" + binding,
                                          "iv", styleName(style), formatName(fmt), w, h, reason);
                            p.emitSkipped("depth_fi_matrix",
                                          "depth_fi_" + std::string(formatName(fmt)) + "_" + styleName(style) +
                                              "_" + std::to_string(w) + "x" + std::to_string(h) + "_" + binding,
                                          "fi", styleName(style), formatName(fmt), w, h, reason);
                        }
                    }
                    continue;
                }
                for (const char* binding : bindings) {
                    runDepthOpCase(p, target, OpKind::Fv, binding);
                }
                if (fmt == TargetFormat::D24S8) {
                    for (const char* binding : bindings) {
                        runDepthOpCase(p, target, OpKind::Iv, binding);
                    }
                    for (const char* binding : bindings) {
                        runDepthOpCase(p, target, OpKind::Fi, binding);
                    }
                }
                destroyTarget(api, target);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Helper: error-case observation and JSON
// ---------------------------------------------------------------------------
struct ErrorObservation {
    std::vector<GLenum> namedErrors;
    std::vector<GLenum> referenceErrors;
    GLint drawAfter = -1;
    GLint readAfter = -1;
    bool bindingsPreserved = false;
    bool contentChecked = false;
    bool contentUnchanged = true;
    bool readbackOk = true;
    std::string contentSummary;
};

std::string errorCaseStatus(const ErrorObservation& obs, const std::vector<GLenum>& expected,
                            bool differentialOnly, bool referenceApplicable) {
    if (!obs.readbackOk) return "SETUP_ERROR";
    if (differentialOnly) {
        if (referenceApplicable && obs.namedErrors != obs.referenceErrors) return "DIVERGENT";
    } else {
        if (obs.namedErrors != expected) return "DIVERGENT";
        if (referenceApplicable && obs.referenceErrors != expected) return "DIVERGENT";
    }
    if (!obs.bindingsPreserved) return "DIVERGENT";
    if (obs.contentChecked && !obs.contentUnchanged) return "DIVERGENT";
    return "PASS";
}

std::string errorCaseSummary(const ErrorObservation& obs, const std::vector<GLenum>& expected,
                             const std::string& description, bool differentialOnly, bool referenceApplicable) {
    std::ostringstream os;
    if (differentialOnly && referenceApplicable) {
        os << description << ": named errors=[" << errorsText(obs.namedErrors) << "] reference errors=["
           << errorsText(obs.referenceErrors) << "]";
    } else if (referenceApplicable) {
        os << description << ": named errors=[" << errorsText(obs.namedErrors) << "] expected=["
           << errorsText(expected) << "] reference=[" << errorsText(obs.referenceErrors) << "]";
    } else {
        os << description << ": named errors=[" << errorsText(obs.namedErrors) << "] spec-expected=["
           << errorsText(expected) << "] (reference bind+clear not applicable)";
    }
    os << " bindingsPreserved=" << (obs.bindingsPreserved ? "true" : "false");
    if (obs.contentChecked) os << " contentUnchanged=" << (obs.contentUnchanged ? "true" : "false");
    return os.str();
}

void emitErrorCase(Probe& p, const std::string& id, const std::string& category, const std::string& op,
                   const std::string& style, const std::string& format, int width, int height,
                   const std::string& description, const std::vector<GLenum>& expected,
                   const ErrorObservation& obs, bool differentialOnly, JsonObject* extra = nullptr,
                   bool referenceApplicable = true) {
    const std::string status = errorCaseStatus(obs, expected, differentialOnly, referenceApplicable);
    JsonObject o;
    o.str("id", id).str("op", op).str("objectStyle", style).str("format", format);
    o.num("width", width).num("height", height);
    o.boolean("driverDefect", status == "DIVERGENT");
    o.str("summary", errorCaseSummary(obs, expected, description, differentialOnly, referenceApplicable));
    o.boolean("differentialOnly", differentialOnly);
    o.boolean("referenceApplicable", referenceApplicable);
    {
        JsonObject exp;
        exp.raw("errors", errorsJson(expected));
        exp.num("firstError", expected.empty() ? 0 : static_cast<long long>(expected.front()));
        o.raw("expected", exp.done());
    }
    {
        JsonObject named;
        named.raw("errors", errorsJson(obs.namedErrors));
        named.num("firstError", obs.namedErrors.empty() ? 0 : static_cast<long long>(obs.namedErrors.front()));
        named.num("drawBindingAfter", obs.drawAfter).num("readBindingAfter", obs.readAfter);
        named.boolean("bindingsPreserved", obs.bindingsPreserved);
        if (obs.contentChecked) {
            named.boolean("contentUnchanged", obs.contentUnchanged).str("contentDetail", obs.contentSummary);
        }
        o.raw("named", named.done());
    }
    if (referenceApplicable) {
        JsonObject ref;
        ref.raw("errors", errorsJson(obs.referenceErrors));
        ref.num("firstError", obs.referenceErrors.empty() ? 0 : static_cast<long long>(obs.referenceErrors.front()));
        o.raw("reference", ref.done());
    } else {
        o.null("reference");
    }
    const std::string extras = extra != nullptr ? extra->os.str() : std::string();
    if (!extras.empty()) {
        // Merge extra fields into the same case object.
        std::string base = o.done();
        base.pop_back();  // remove closing brace
        base += ", " + extras;
        base += ", \"category\": \"" + jsonString(category) + "\", \"status\": \"" + jsonString(status) + "\"}";
        p.addCase(category, status, base);
    } else {
        p.emitJson(category, status, o);
    }
}

// ---------------------------------------------------------------------------
// Case group 2: scissor, depth mask, clamping, pre-existing errors
// ---------------------------------------------------------------------------
void runScissorCase(Probe& p, const Target& target) {
    const Api& api = p.api;
    const std::string id = "scissor_fv_depth_dsa_64x64_unbound_other";
    const std::string category = "behavior_scissor";
    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    const float prefill = 0.25f;
    const float targetValue = 1.0f;
    const int sx = 16, sy = 12, sw = 40, sh = 30;
    const size_t expectedInside = static_cast<size_t>(sw) * static_cast<size_t>(sh);
    const size_t expectedOutside = static_cast<size_t>(target.width) * target.height - expectedInside;
    auto emitSetup = [&](const std::string& reason) {
        p.emitSetupError(category, id, "fv", styleName(target.style), formatName(target.format), target.width,
                         target.height, reason);
    };

    setBindings(api, expectedDraw, expectedRead);
    drainErrors(api);
    std::vector<GLenum> errors;
    prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
    if (!errors.empty()) { emitSetup("prefill errors=" + errorsText(errors)); return; }

    // Reference scissored clear via bind + glClearBufferfv.
    api.Enable(GL_SCISSOR_TEST);
    api.Scissor(sx, sy, sw, sh);
    float one = targetValue;
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    api.ClearBufferfv(GL_DEPTH, 0, &one);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
    api.Disable(GL_SCISSOR_TEST);
    api.Finish();
    const std::vector<GLenum> refErrors = captureErrors(api);
    if (!refErrors.empty()) { emitSetup("reference scissored clear errors=" + errorsText(refErrors)); return; }
    std::vector<float> refValues;
    std::vector<GLenum> readErrors;
    if (!readDepth(api, target, refValues, readErrors)) {
        emitSetup("reference readback errors=" + errorsText(readErrors));
        return;
    }
    ValueStats refStats = classifyFloats(refValues, prefill, targetValue);

    // Re-prefill and run named clear under scissor.
    setBindings(api, expectedDraw, expectedRead);
    prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
    if (!errors.empty()) { emitSetup("re-prefill errors=" + errorsText(errors)); return; }
    api.Enable(GL_SCISSOR_TEST);
    api.Scissor(sx, sy, sw, sh);
    setBindings(api, expectedDraw, expectedRead);
    drainErrors(api);
    api.ClearNamedFramebufferfv(target.fbo, GL_DEPTH, 0, &one);
    api.Finish();
    const std::vector<GLenum> namedErrors = captureErrors(api);
    const bool scissorStillEnabled = api.IsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
    GLint boxAfter[4] = {0, 0, 0, 0};
    api.GetIntegerv(GL_SCISSOR_BOX, boxAfter);
    const bool boxUnchanged = boxAfter[0] == sx && boxAfter[1] == sy && boxAfter[2] == sw && boxAfter[3] == sh;
    GLint drawAfter = -1;
    GLint readAfter = -1;
    getBindings(api, drawAfter, readAfter);
    api.Disable(GL_SCISSOR_TEST);
    const bool bindingsPreserved =
        static_cast<GLuint>(drawAfter) == expectedDraw && static_cast<GLuint>(readAfter) == expectedRead;
    std::vector<float> namedValues;
    if (!readDepth(api, target, namedValues, readErrors)) {
        emitSetup("named readback errors=" + errorsText(readErrors));
        return;
    }
    const ValueStats namedStats = classifyFloats(namedValues, prefill, targetValue);
    const bool refOk = refStats.atTarget == expectedInside && refStats.atPrefill == expectedOutside;
    const bool namedOk = namedStats.atTarget == expectedInside && namedStats.atPrefill == expectedOutside;
    const bool errorsOk = namedErrors.empty();
    const bool pass = refOk && namedOk && errorsOk && bindingsPreserved && scissorStillEnabled && boxUnchanged;
    std::string status = pass ? "PASS" : (refOk ? "DIVERGENT" : "SETUP_ERROR");

    JsonObject o;
    o.str("id", id).str("op", "fv").str("buffer", "GL_DEPTH");
    o.str("objectStyle", styleName(target.style)).str("format", formatName(target.format));
    o.num("width", target.width).num("height", target.height).str("binding", "unbound_other");
    o.boolean("driverDefect", status == "DIVERGENT");
    {
        JsonObject scissor;
        scissor.num("x", sx).num("y", sy).num("width", sw).num("height", sh);
        o.raw("scissorRect", scissor.done());
    }
    o.unum("expectedInsideOnes", expectedInside).unum("expectedOutsidePrefill", expectedOutside);
    std::ostringstream summary;
    summary << "scissored named depth clear inside(1.0)=" << namedStats.atTarget << " outside(0.25)="
            << namedStats.atPrefill << " expected inside=" << expectedInside << " outside=" << expectedOutside
            << " errors=[" << errorsText(namedErrors) << "] scissorEnabledAfter="
            << (scissorStillEnabled ? "true" : "false") << " scissorBoxUnchanged="
            << (boxUnchanged ? "true" : "false");
    o.str("summary", summary.str());
    {
        JsonObject named;
        named.raw("errors", errorsJson(namedErrors));
        named.num("firstError", namedErrors.empty() ? 0 : static_cast<long long>(namedErrors.front()));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved);
        named.boolean("scissorEnabledAfter", scissorStillEnabled);
        named.boolean("scissorBoxUnchanged", boxUnchanged);
        named.raw("depth", statsJson(namedStats));
        o.raw("named", named.done());
    }
    {
        JsonObject ref;
        ref.raw("errors", errorsJson(refErrors));
        ref.raw("depth", statsJson(refStats));
        o.raw("reference", ref.done());
    }
    p.emitJson(category, status, o);
}

void runDepthMaskCase(Probe& p, const Target& target) {
    const Api& api = p.api;
    const std::string id = "depth_mask_false_fv_depth_dsa_64x64_unbound_other";
    const std::string category = "behavior_depth_mask";
    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    const float prefill = 0.25f;
    const float targetValue = 1.0f;
    auto emitSetup = [&](const std::string& reason) {
        p.emitSetupError(category, id, "fv", styleName(target.style), formatName(target.format), target.width,
                         target.height, reason);
    };
    std::vector<GLenum> errors;
    setBindings(api, expectedDraw, expectedRead);
    drainErrors(api);
    prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
    if (!errors.empty()) { emitSetup("prefill errors=" + errorsText(errors)); return; }

    // Reference with mask disabled.
    api.DepthMask(static_cast<GLboolean>(0));
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    float one = targetValue;
    api.ClearBufferfv(GL_DEPTH, 0, &one);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
    const bool refMaskAfter = api.GetBooleanv != nullptr ? ([&]() {
        GLboolean m = 1;
        api.GetBooleanv(GL_DEPTH_WRITEMASK, &m);
        return m == 0;
    })() : true;
    api.DepthMask(static_cast<GLboolean>(1));
    api.Finish();
    const std::vector<GLenum> refErrors = captureErrors(api);
    if (!refErrors.empty()) { emitSetup("reference masked clear errors=" + errorsText(refErrors)); return; }
    std::vector<float> refValues;
    std::vector<GLenum> readErrors;
    if (!readDepth(api, target, refValues, readErrors)) {
        emitSetup("reference readback errors=" + errorsText(readErrors));
        return;
    }
    ValueStats refStats = classifyFloats(refValues, prefill, targetValue);
    if (refStats.atPrefill != refStats.total) {
        emitSetup("reference masked clear unexpectedly modified depth");
        return;
    }

    // Named call under mask disabled.
    setBindings(api, expectedDraw, expectedRead);
    prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
    if (!errors.empty()) { emitSetup("re-prefill errors=" + errorsText(errors)); return; }
    api.DepthMask(static_cast<GLboolean>(0));
    setBindings(api, expectedDraw, expectedRead);
    drainErrors(api);
    api.ClearNamedFramebufferfv(target.fbo, GL_DEPTH, 0, &one);
    api.Finish();
    const std::vector<GLenum> namedErrors = captureErrors(api);
    bool maskStillFalse = true;
    if (api.GetBooleanv != nullptr) {
        GLboolean m = 1;
        api.GetBooleanv(GL_DEPTH_WRITEMASK, &m);
        maskStillFalse = m == 0;
    }
    GLint drawAfter = -1;
    GLint readAfter = -1;
    getBindings(api, drawAfter, readAfter);
    api.DepthMask(static_cast<GLboolean>(1));
    const bool bindingsPreserved =
        static_cast<GLuint>(drawAfter) == expectedDraw && static_cast<GLuint>(readAfter) == expectedRead;
    std::vector<float> namedValues;
    if (!readDepth(api, target, namedValues, readErrors)) {
        emitSetup("named readback errors=" + errorsText(readErrors));
        return;
    }
    const ValueStats namedStats = classifyFloats(namedValues, prefill, targetValue);
    const bool namedOk = namedStats.atPrefill == namedStats.total;
    const bool pass = namedErrors.empty() && bindingsPreserved && namedOk && maskStillFalse && refMaskAfter;
    const std::string status = pass ? "PASS" : "DIVERGENT";
    std::ostringstream summary;
    summary << "depth mask GL_FALSE named clear left depth unchanged=" << (namedOk ? "true" : "false")
            << " errors=[" << errorsText(namedErrors) << "] maskStillFalse=" << (maskStillFalse ? "true" : "false")
            << "; observational limit: a skipped/no-op clear is indistinguishable from a correctly masked clear";

    JsonObject o;
    o.str("id", id).str("op", "fv").str("buffer", "GL_DEPTH");
    o.str("objectStyle", styleName(target.style)).str("format", formatName(target.format));
    o.num("width", target.width).num("height", target.height).str("binding", "unbound_other");
    o.boolean("driverDefect", status == "DIVERGENT");
    o.str("summary", summary.str());
    o.str("observationalLimit", "masked no-op indistinguishable from correctly suppressed write; compare with unmasked matrix case");
    {
        JsonObject named;
        named.raw("errors", errorsJson(namedErrors));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved);
        named.boolean("depthMaskStillFalse", maskStillFalse);
        named.raw("depth", statsJson(namedStats));
        o.raw("named", named.done());
    }
    {
        JsonObject ref;
        ref.raw("errors", errorsJson(refErrors));
        ref.raw("depth", statsJson(refStats));
        o.raw("reference", ref.done());
    }
    p.emitJson(category, status, o);
}

void runClampCase(Probe& p, const Target& target, const std::string& id, float prefill, float clearValue) {
    const Api& api = p.api;
    const std::string category = "behavior_value_clamp";
    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    // Expected clamp per glClearDepth/glClearBufferfv semantics: [0,1].
    const float expectedValue = std::min(1.0f, std::max(0.0f, clearValue));
    auto emitSetup = [&](const std::string& reason) {
        p.emitSetupError(category, id, "fv", styleName(target.style), formatName(target.format), target.width,
                         target.height, reason);
    };
    std::vector<GLenum> errors;
    setBindings(api, expectedDraw, expectedRead);
    drainErrors(api);
    prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
    if (!errors.empty()) { emitSetup("prefill errors=" + errorsText(errors)); return; }
    float v = clearValue;
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    api.ClearBufferfv(GL_DEPTH, 0, &v);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
    api.Finish();
    const std::vector<GLenum> refErrors = captureErrors(api);
    std::vector<float> refValues;
    std::vector<GLenum> readErrors;
    if (!readDepth(api, target, refValues, readErrors) || !refErrors.empty()) {
        emitSetup("reference clamp readback failed errors=" + errorsText(refErrors) + "/" + errorsText(readErrors));
        return;
    }
    ValueStats refStats = classifyFloats(refValues, prefill, expectedValue);
    if (refStats.atTarget != refStats.total) {
        emitSetup("reference did not clamp to expected value " + formatFloat(expectedValue));
        return;
    }

    setBindings(api, expectedDraw, expectedRead);
    prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
    if (!errors.empty()) { emitSetup("re-prefill errors=" + errorsText(errors)); return; }
    setBindings(api, expectedDraw, expectedRead);
    drainErrors(api);
    api.ClearNamedFramebufferfv(target.fbo, GL_DEPTH, 0, &v);
    api.Finish();
    const std::vector<GLenum> namedErrors = captureErrors(api);
    GLint drawAfter = -1;
    GLint readAfter = -1;
    getBindings(api, drawAfter, readAfter);
    const bool bindingsPreserved =
        static_cast<GLuint>(drawAfter) == expectedDraw && static_cast<GLuint>(readAfter) == expectedRead;
    std::vector<float> namedValues;
    if (!readDepth(api, target, namedValues, readErrors)) {
        emitSetup("named clamp readback errors=" + errorsText(readErrors));
        return;
    }
    const ValueStats namedStats = classifyFloats(namedValues, prefill, expectedValue);
    const bool pass = namedErrors.empty() && bindingsPreserved && namedStats.atTarget == namedStats.total;
    const std::string status = pass ? "PASS" : "DIVERGENT";
    std::ostringstream summary;
    summary << "clear value " << formatFloat(clearValue) << " expected clamp " << formatFloat(expectedValue)
            << ": atTarget=" << namedStats.atTarget << "/" << namedStats.total << " atPrefill="
            << namedStats.atPrefill << " errors=[" << errorsText(namedErrors) << "]";
    JsonObject o;
    o.str("id", id).str("op", "fv").str("buffer", "GL_DEPTH");
    o.str("objectStyle", styleName(target.style)).str("format", formatName(target.format));
    o.num("width", target.width).num("height", target.height).str("binding", "unbound_other");
    o.real("clearValue", clearValue).real("prefillValue", prefill).real("expectedClampedValue", expectedValue);
    o.boolean("driverDefect", status == "DIVERGENT").str("summary", summary.str());
    {
        JsonObject named;
        named.raw("errors", errorsJson(namedErrors));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved);
        named.raw("depth", statsJson(namedStats));
        o.raw("named", named.done());
    }
    {
        JsonObject ref;
        ref.raw("errors", errorsJson(refErrors));
        ref.raw("depth", statsJson(refStats));
        o.raw("reference", ref.done());
    }
    p.emitJson(category, status, o);
}

void runPreExistingErrorCases(Probe& p, const Target& target) {
    const Api& api = p.api;
    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    const float prefill = 0.25f;

    // A. Valid unbound named depth clear with one pre-existing GL error.
    {
        const std::string id = "pre_existing_error_fv_depth_dsa_64x64_unbound_other";
        const std::string category = "behavior_error_preservation";
        auto emitSetup = [&](const std::string& reason) {
            p.emitSetupError(category, id, "fv", styleName(target.style), formatName(target.format), target.width,
                             target.height, reason);
        };
        std::vector<GLenum> errors;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
        if (!errors.empty()) { emitSetup("prefill errors=" + errorsText(errors)); return; }
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        api.Enable(0xDEAD);  // queues GL_INVALID_ENUM without clearing it
        float one = 1.0f;
        api.ClearNamedFramebufferfv(target.fbo, GL_DEPTH, 0, &one);
        api.Finish();
        const std::vector<GLenum> captured = captureErrors(api);  // FIFO: pre-existing first
        GLint drawAfter = -1;
        GLint readAfter = -1;
        getBindings(api, drawAfter, readAfter);
        const bool bindingsPreserved =
            static_cast<GLuint>(drawAfter) == expectedDraw && static_cast<GLuint>(readAfter) == expectedRead;
        const bool preExistingPreserved = !captured.empty() && captured.front() == GL_INVALID_ENUM;
        std::vector<float> values;
        std::vector<GLenum> readErrors;
        if (!readDepth(api, target, values, readErrors)) { emitSetup("readback errors=" + errorsText(readErrors)); return; }
        const ValueStats namedStats = classifyFloats(values, prefill, 1.0f);
        const bool contentOk = namedStats.atTarget == namedStats.total;
        const bool operationAddedError = captured.size() > 1;
        const bool expectedFifo = captured.size() == 1 && captured.front() == GL_INVALID_ENUM;
        const bool pass = expectedFifo && bindingsPreserved && contentOk && !readErrors.size();
        const std::string status = pass ? "PASS" : "DIVERGENT";
        std::ostringstream summary;
        summary << "pre-existing GL_INVALID_ENUM prior to valid unbound named clear: FIFO=[" << errorsText(captured)
                << "] expected=[1280] preExistingPreserved=" << (preExistingPreserved ? "true" : "false")
                << " operationAddedError=" << (operationAddedError ? "true" : "false")
                << " targetWritten=" << (contentOk ? "true" : "false");
        JsonObject o;
        o.str("id", id).str("op", "fv").str("buffer", "GL_DEPTH");
        o.str("objectStyle", styleName(target.style)).str("format", formatName(target.format));
        o.num("width", target.width).num("height", target.height).str("binding", "unbound_other");
        o.boolean("driverDefect", status == "DIVERGENT").str("summary", summary.str());
        o.raw("expected", "{\"errors\": [1280], \"firstError\": 1280}");
        JsonObject named;
        named.raw("errors", errorsJson(captured));
        named.num("firstError", captured.empty() ? 0 : static_cast<long long>(captured.front()));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved);
        named.boolean("preExistingErrorPreserved", preExistingPreserved);
        named.boolean("operationAddedError", operationAddedError);
        named.raw("depth", statsJson(namedStats));
        o.raw("named", named.done());
        p.emitJson(category, status, o);
    }

    // B. Invalid drawbuffer with a pre-existing error: FIFO must be [1280, 1281].
    {
        const std::string id = "pre_existing_error_invalid_drawbuffer_fv_depth_dsa_64x64";
        const std::string category = "behavior_error_preservation";
        auto emitSetup = [&](const std::string& reason) {
            p.emitSetupError(category, id, "fv", styleName(target.style), formatName(target.format), target.width,
                             target.height, reason);
        };
        std::vector<GLenum> errors;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
        if (!errors.empty()) { emitSetup("prefill errors=" + errorsText(errors)); return; }
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        api.Enable(0xDEAD);  // pre-existing GL_INVALID_ENUM
        float one = 1.0f;
        api.ClearNamedFramebufferfv(target.fbo, GL_DEPTH, 1, &one);  // invalid drawbuffer
        api.Finish();
        const std::vector<GLenum> captured = captureErrors(api);
        GLint drawAfter = -1;
        GLint readAfter = -1;
        getBindings(api, drawAfter, readAfter);
        const bool bindingsPreserved =
            static_cast<GLuint>(drawAfter) == expectedDraw && static_cast<GLuint>(readAfter) == expectedRead;
        std::vector<float> values;
        std::vector<GLenum> readErrors;
        if (!readDepth(api, target, values, readErrors)) { emitSetup("readback errors=" + errorsText(readErrors)); return; }
        const ValueStats namedStats = classifyFloats(values, prefill, 1.0f);
        const bool contentUnchanged = namedStats.atPrefill == namedStats.total;
        // OpenGL records only one error flag at a time: while GL_INVALID_ENUM is
        // already pending, the new GL_INVALID_VALUE from drawbuffer=1 is not
        // recorded until glGetError resets the flag (see glGetError refpage).
        const std::vector<GLenum> expected = {GL_INVALID_ENUM};
        const bool pass = captured == expected && bindingsPreserved && contentUnchanged;
        const std::string status = pass ? "PASS" : "DIVERGENT";
        std::ostringstream summary;
        summary << "pre-existing GL_INVALID_ENUM then named clear with drawbuffer=1: FIFO=[" << errorsText(captured)
                << "] expected=[1280] (single GL error flag suppresses additional error until glGetError) contentUnchanged="
                << (contentUnchanged ? "true" : "false");
        JsonObject o;
        o.str("id", id).str("op", "fv").str("buffer", "GL_DEPTH");
        o.str("objectStyle", styleName(target.style)).str("format", formatName(target.format));
        o.num("width", target.width).num("height", target.height);
        o.boolean("driverDefect", status == "DIVERGENT").str("summary", summary.str());
        o.raw("expected", "{\"errors\": [1280], \"firstError\": 1280}");
        JsonObject named;
        named.raw("errors", errorsJson(captured));
        named.num("firstError", captured.empty() ? 0 : static_cast<long long>(captured.front()));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved);
        named.boolean("contentUnchanged", contentUnchanged);
        named.raw("depth", statsJson(namedStats));
        o.raw("named", named.done());
        p.emitJson(category, status, o);
    }
}

// ---------------------------------------------------------------------------
// Case group 3: invalid names, deleted FBO, incomplete FBO, depth-less FBO
// ---------------------------------------------------------------------------
void runInvalidTargetCases(Probe& p, Target& workDepth) {
    const Api& api = p.api;
    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    const float prefill = 0.25f;

    // A. Arbitrary invalid FBO name.
    {
        const std::string id = "invalid_fbo_name_arbitrary_fv_depth";
        std::vector<GLenum> errors;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        prefillBound(api, workDepth, OpKind::Fv, expectedDraw, prefill, 0, errors);
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        float one = 1.0f;
        const GLuint badName = 0x00FFFFFFu;
        const GLboolean isFb = api.IsFramebuffer(badName);
        api.ClearNamedFramebufferfv(badName, GL_DEPTH, 0, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;
        std::vector<float> values;
        std::vector<GLenum> readErrors;
        obs.readbackOk = readDepth(api, workDepth, values, readErrors);
        const ValueStats stats = classifyFloats(values, prefill, 1.0f);
        obs.contentChecked = true;
        obs.contentUnchanged = stats.atPrefill == stats.total;
        obs.contentSummary = "target atPrefill=" + std::to_string(stats.atPrefill) + "/" + std::to_string(stats.total);
        JsonObject extra;
        extra.boolean("isFramebuffer", isFb == GL_TRUE).num("invalidFboName", badName);
        emitErrorCase(p, id, "invalid_target", "fv", styleName(workDepth.style), formatName(workDepth.format),
                      workDepth.width, workDepth.height, "named clear on arbitrary nonexistent FBO name",
                      {GL_INVALID_OPERATION}, obs, false, &extra, false);
    }

    // B. Generated-but-never-bound FBO name.
    {
        const std::string id = "invalid_fbo_name_generated_unbound_fv_depth";
        GLuint unusedName = 0;
        api.GenFramebuffers(1, &unusedName);
        std::vector<GLenum> errors;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        prefillBound(api, workDepth, OpKind::Fv, expectedDraw, prefill, 0, errors);
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        const GLboolean isFb = api.IsFramebuffer(unusedName);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(unusedName, GL_DEPTH, 0, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;
        std::vector<float> values;
        std::vector<GLenum> readErrors;
        obs.readbackOk = readDepth(api, workDepth, values, readErrors);
        const ValueStats stats = classifyFloats(values, prefill, 1.0f);
        obs.contentChecked = true;
        obs.contentUnchanged = stats.atPrefill == stats.total;
        obs.contentSummary = "target atPrefill=" + std::to_string(stats.atPrefill) + "/" + std::to_string(stats.total);
        JsonObject extra;
        extra.boolean("isFramebuffer", isFb == GL_TRUE).num("generatedFboName", unusedName);
        emitErrorCase(p, id, "invalid_target", "fv", styleName(workDepth.style), formatName(workDepth.format),
                      workDepth.width, workDepth.height, "named clear on generated-but-never-bound FBO name",
                      {GL_INVALID_OPERATION}, obs, false, &extra, false);
        api.DeleteFramebuffers(1, &unusedName);
        drainErrors(api);
    }

    // C. Deleted FBO name (texture still alive; content must stay unchanged).
    {
        const std::string id = "deleted_fbo_fv_depth_dsa_64x64";
        Target t;
        std::string failure;
        if (!createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::D24, 64, 64, t, failure)) {
            p.emitSetupError("deleted_fbo", id, "fv", "dsa_immutable", "D24", 64, 64,
                             "setup target creation failed: " + failure);
            return;
        }
        std::vector<GLenum> errors;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        prefillBound(api, t, OpKind::Fv, expectedDraw, prefill, 0, errors);
        if (!errors.empty()) {
            destroyTarget(api, t);
            p.emitSetupError("deleted_fbo", id, "fv", "dsa_immutable", "D24", 64, 64,
                             "prefill errors=" + errorsText(errors));
            return;
        }
        const GLuint staleFbo = t.fbo;
        api.DeleteFramebuffers(1, &t.fbo);
        t.fbo = 0;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        const GLboolean isFb = api.IsFramebuffer(staleFbo);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(staleFbo, GL_DEPTH, 0, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;
        std::vector<float> values;
        std::vector<GLenum> readErrors;
        obs.readbackOk = readDepth(api, t, values, readErrors);
        const ValueStats stats = classifyFloats(values, prefill, 1.0f);
        obs.contentChecked = true;
        obs.contentUnchanged = stats.atPrefill == stats.total;
        obs.contentSummary = "texture atPrefill=" + std::to_string(stats.atPrefill) + "/" + std::to_string(stats.total);
        JsonObject extra;
        extra.boolean("isFramebuffer", isFb == GL_TRUE).num("deletedFboName", staleFbo);
        emitErrorCase(p, id, "invalid_target", "fv", "dsa_immutable", "D24", 64, 64,
                      "named clear on deleted FBO name", {GL_INVALID_OPERATION}, obs, false, &extra, false);
        destroyTarget(api, t);
    }

    // D. Incomplete FBO: missing attachment. Differential vs bound clear.
    {
        const std::string id = "incomplete_fbo_missing_attachment_fv_depth";
        drainErrors(api);
        GLuint fbo = 0;
        api.CreateFramebuffers(1, &fbo);
        api.NamedFramebufferDrawBuffers(fbo, 0, nullptr);
        const GLenum status = api.CheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER);
        const std::vector<GLenum> statusErrors = captureErrors(api);
        if (status == GL_FRAMEBUFFER_COMPLETE) {
            api.DeleteFramebuffers(1, &fbo);
            p.emitSkipped("incomplete_fbo", id, "fv", "dsa_immutable", "D24", 64, 64,
                          "FBO with no attachments unexpectedly reported complete");
            return;
        }
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;

        // Reference: bind incomplete FBO + glClearBufferfv.
        drainErrors(api);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        api.ClearBufferfv(GL_DEPTH, 0, &one);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
        api.Finish();
        obs.referenceErrors = captureErrors(api);
        GLint drawAfterRef = -1;
        GLint readAfterRef = -1;
        getBindings(api, drawAfterRef, readAfterRef);

        JsonObject extra;
        extra.num("framebufferStatus", status).str("framebufferStatusName", framebufferStatusName(status));
        if (!statusErrors.empty()) extra.raw("statusProbeErrorsList", errorsJson(statusErrors));
        emitErrorCase(p, id, "incomplete_fbo", "fv", "dsa_immutable", "D24", 64, 64,
                      "named clear on incomplete FBO (modeled via missing attachment), differential vs bind+glClearBufferfv",
                      {GL_INVALID_FRAMEBUFFER_OPERATION}, obs, true, &extra);
        api.DeleteFramebuffers(1, &fbo);
        drainErrors(api);
    }

    // E. Incomplete FBO: incomplete attachment (texture with no storage).
    {
        const std::string id = "incomplete_fbo_incomplete_attachment_fv_depth";
        drainErrors(api);
        GLuint tex = 0;
        GLuint fbo = 0;
        api.CreateTextures(GL_TEXTURE_2D, 1, &tex);
        api.CreateFramebuffers(1, &fbo);
        api.NamedFramebufferTexture(fbo, GL_DEPTH_ATTACHMENT, tex, 0);
        api.NamedFramebufferDrawBuffers(fbo, 0, nullptr);
        const GLenum status = api.CheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER);
        const std::vector<GLenum> statusErrors = captureErrors(api);
        if (status == GL_FRAMEBUFFER_COMPLETE) {
            api.DeleteFramebuffers(1, &fbo);
            api.DeleteTextures(1, &tex);
            p.emitSkipped("incomplete_fbo", id, "fv", "dsa_immutable", "D24", 64, 64,
                          "FBO with storage-less depth attachment unexpectedly reported complete");
            return;
        }
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;

        drainErrors(api);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        api.ClearBufferfv(GL_DEPTH, 0, &one);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
        api.Finish();
        obs.referenceErrors = captureErrors(api);

        JsonObject extra;
        extra.num("framebufferStatus", status).str("framebufferStatusName", framebufferStatusName(status));
        if (!statusErrors.empty()) extra.raw("statusProbeErrorsList", errorsJson(statusErrors));
        emitErrorCase(p, id, "incomplete_fbo", "fv", "dsa_immutable", "D24", 64, 64,
                      "named clear on incomplete FBO (storage-less attachment), differential vs bind+glClearBufferfv",
                      {GL_INVALID_FRAMEBUFFER_OPERATION}, obs, true, &extra);
        api.DeleteFramebuffers(1, &fbo);
        api.DeleteTextures(1, &tex);
        drainErrors(api);
    }

    // F. Complete depth-less FBO clearing GL_DEPTH (differential no-op).
    {
        const std::string id = "complete_depthless_fbo_fv_depth";
        Target colorOnly;
        std::string failure;
        if (!createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::RGBA8, 64, 64, colorOnly, failure)) {
            p.emitSetupError("depthless_fbo", id, "fv", "dsa_immutable", "RGBA8", 64, 64,
                             "setup target creation failed: " + failure);
            return;
        }
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(colorOnly.fbo, GL_DEPTH, 0, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;
        drainErrors(api);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, colorOnly.fbo);
        api.ClearBufferfv(GL_DEPTH, 0, &one);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
        api.Finish();
        obs.referenceErrors = captureErrors(api);
        emitErrorCase(p, id, "depthless_fbo", "fv", "dsa_immutable", "RGBA8", 64, 64,
                      "named GL_DEPTH clear on complete FBO without depth attachment, differential vs bind+glClearBufferfv",
                      {}, obs, true);
        destroyTarget(api, colorOnly);
    }
}

// ---------------------------------------------------------------------------
// Case group 4: invalid buffer enums / drawbuffer for fv, iv, fi
// ---------------------------------------------------------------------------
struct InvalidCall {
    std::string id;
    std::string op;
    GLenum buffer = 0;
    GLint drawbuffer = 0;
    std::vector<GLenum> expected;
    std::string description;
    // Which target content to verify unchanged: 0 none, 1 depth, 2 stencil.
    int contentKind = 0;
};

void runInvalidArgumentGroup(Probe& p, const Target& depthTarget, const Target& dsTarget) {
    const Api& api = p.api;
    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    const float prefill = 0.25f;

    const InvalidCall calls[] = {
        {"invalid_drawbuffer_fv_depth_dsa_64x64", "fv", GL_DEPTH, 1, {GL_INVALID_VALUE},
         "fv GL_DEPTH with drawbuffer=1", 1},
        {"invalid_buffer_fv_stencil_dsa_64x64", "fv", GL_STENCIL, 0, {GL_INVALID_ENUM},
         "fv with GL_STENCIL buffer enum", 1},
        {"invalid_buffer_fv_bogus_dsa_64x64", "fv", 0x1234, 0, {GL_INVALID_ENUM},
         "fv with bogus buffer enum 0x1234", 1},
        {"invalid_drawbuffer_iv_stencil_ds_dsa_64x64", "iv", GL_STENCIL, 1, {GL_INVALID_VALUE},
         "iv GL_STENCIL with drawbuffer=1", 2},
        {"invalid_buffer_iv_depth_ds_dsa_64x64", "iv", GL_DEPTH, 0, {GL_INVALID_ENUM},
         "iv with GL_DEPTH buffer enum", 2},
        {"invalid_buffer_iv_bogus_ds_dsa_64x64", "iv", 0x1234, 0, {GL_INVALID_ENUM},
         "iv with bogus buffer enum 0x1234", 2},
        {"invalid_drawbuffer_fi_ds_dsa_64x64", "fi", GL_DEPTH_STENCIL, 1, {GL_INVALID_VALUE},
         "fi GL_DEPTH_STENCIL with drawbuffer=1", 0},
        {"invalid_buffer_fi_color_ds_dsa_64x64", "fi", GL_COLOR, 0, {GL_INVALID_ENUM},
         "fi with GL_COLOR buffer enum", 0},
        {"invalid_buffer_fi_depth_ds_dsa_64x64", "fi", GL_DEPTH, 0, {GL_INVALID_ENUM},
         "fi with GL_DEPTH buffer enum", 0},
    };

    for (const InvalidCall& call : calls) {
        const Target& target = (call.op == "fv") ? depthTarget : dsTarget;
        const OpKind opKind = (call.op == "fv") ? OpKind::Fv : (call.op == "iv" ? OpKind::Iv : OpKind::Fi);
        const OpValues values = opValues(opKind);
        std::vector<GLenum> errors;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        if (target.format == TargetFormat::D24S8) {
            // Prefill both aspects for ds target.
            api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
            const GLfloat d = prefill;
            const GLint s = 0;
            api.ClearBufferfi(GL_DEPTH_STENCIL, 0, d, s);
            api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
            api.Finish();
            errors = captureErrors(api);
        } else {
            prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, errors);
        }
        if (!errors.empty()) {
            p.emitSetupError("invalid_arguments", call.id, call.op, styleName(target.style),
                             formatName(target.format), target.width, target.height,
                             "prefill errors=" + errorsText(errors));
            continue;
        }

        // Helper lambdas to issue named and reference calls with caller buffer/drawbuffer.
        auto issueNamed = [&]() {
            if (opKind == OpKind::Fv) {
                const GLfloat v = values.targetDepth;
                api.ClearNamedFramebufferfv(target.fbo, call.buffer, call.drawbuffer, &v);
            } else if (opKind == OpKind::Iv) {
                const GLint v = values.targetStencil;
                api.ClearNamedFramebufferiv(target.fbo, call.buffer, call.drawbuffer, &v);
            } else {
                api.ClearNamedFramebufferfi(target.fbo, call.buffer, call.drawbuffer, values.targetDepth,
                                            values.targetStencil);
            }
        };
        auto issueReference = [&]() {
            api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
            if (opKind == OpKind::Fv) {
                const GLfloat v = values.targetDepth;
                api.ClearBufferfv(call.buffer, call.drawbuffer, &v);
            } else if (opKind == OpKind::Iv) {
                const GLint v = values.targetStencil;
                api.ClearBufferiv(call.buffer, call.drawbuffer, &v);
            } else {
                api.ClearBufferfi(call.buffer, call.drawbuffer, values.targetDepth, values.targetStencil);
            }
            api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
            api.Finish();
        };

        // Reference first, then re-prefill, then named.
        drainErrors(api);
        issueReference();
        const std::vector<GLenum> refErrors = captureErrors(api);
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        if (target.format == TargetFormat::D24S8) {
            api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
            const GLfloat d = prefill;
            const GLint s = 0;
            api.ClearBufferfi(GL_DEPTH_STENCIL, 0, d, s);
            api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
            api.Finish();
            (void)captureErrors(api);
        } else {
            std::vector<GLenum> reErr;
            prefillBound(api, target, OpKind::Fv, expectedDraw, prefill, 0, reErr);
            (void)reErr;
        }
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        issueNamed();
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        obs.referenceErrors = refErrors;
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;

        if (call.contentKind == 1) {
            std::vector<float> valuesOut;
            std::vector<GLenum> readErrors;
            obs.readbackOk = readDepth(api, target, valuesOut, readErrors);
            const ValueStats stats = classifyFloats(valuesOut, prefill, 1.0f);
            obs.contentChecked = true;
            obs.contentUnchanged = stats.atPrefill == stats.total;
            obs.contentSummary = "depth atPrefill=" + std::to_string(stats.atPrefill) + "/" +
                                 std::to_string(stats.total);
        } else if (call.contentKind == 2) {
            std::vector<std::uint8_t> valuesOut;
            std::vector<GLenum> readErrors;
            obs.readbackOk = readStencil(api, target, valuesOut, readErrors);
            const ValueStats stats = classifyBytes(valuesOut, 0, values.targetStencil);
            obs.contentChecked = true;
            obs.contentUnchanged = stats.atPrefill == stats.total;
            obs.contentSummary = "stencil atPrefill=" + std::to_string(stats.atPrefill) + "/" +
                                 std::to_string(stats.total);
        }
        emitErrorCase(p, call.id, "invalid_arguments", call.op, styleName(target.style),
                      formatName(target.format), target.width, target.height, call.description, call.expected, obs,
                      false);
    }
}

// ---------------------------------------------------------------------------
// Case group 5: color fv clears on RGBA8 targets (differential)
// ---------------------------------------------------------------------------
struct ColorRead {
    bool ok = false;
    std::vector<std::uint8_t> pixels;
    size_t matchingTarget = 0;
    size_t totalPixels = 0;
    std::uint8_t first[4] = {0, 0, 0, 0};
};

ColorRead readColorAgainstTarget(const Probe& p, const Target& target, const std::uint8_t targetBytes[4]) {
    ColorRead r;
    std::vector<GLenum> errors;
    if (!readColor(p.api, target, r.pixels, errors)) {
        r.ok = false;
        return r;
    }
    r.ok = true;
    r.totalPixels = r.pixels.size() / 4;
    if (r.pixels.size() >= 4) {
        for (int i = 0; i < 4; ++i) r.first[i] = r.pixels[static_cast<size_t>(i)];
    }
    for (size_t px = 0; px < r.totalPixels; ++px) {
        bool match = true;
        for (int c = 0; c < 4; ++c) {
            const int diff = static_cast<int>(r.pixels[px * 4 + static_cast<size_t>(c)]) -
                             static_cast<int>(targetBytes[c]);
            if (diff < -1 || diff > 1) {
                match = false;
                break;
            }
        }
        if (match) ++r.matchingTarget;
    }
    return r;
}

void runColorCase(Probe& p, const Target& target, const std::string& binding) {
    const Api& api = p.api;
    const std::string category = "color_fv_matrix";
    const std::string id = "color_fv_RGBA8_" + std::string(styleName(target.style)) + "_" +
                           std::to_string(target.width) + "x" + std::to_string(target.height) + "_" + binding;
    const BindingExpectation exp = bindingExpectation(p, target, binding);
    const GLfloat prefillColor[4] = {0.25f, 0.25f, 0.25f, 1.0f};
    const GLfloat clearColor[4] = {1.0f, 0.5f, 0.0f, 1.0f};
    const std::uint8_t targetBytes[4] = {255, 128, 0, 255};
    auto emitSetup = [&](const std::string& reason) {
        p.emitSetupError(category, id, "fv", styleName(target.style), formatName(target.format), target.width,
                         target.height, reason);
    };

    setBindings(api, exp.draw, exp.read);
    drainErrors(api);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    api.ClearBufferfv(GL_COLOR, 0, prefillColor);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, exp.draw);
    api.Finish();
    std::vector<GLenum> errors = captureErrors(api);
    if (!errors.empty()) { emitSetup("prefill errors=" + errorsText(errors)); return; }

    // Reference color clear via bind + glClearBufferfv.
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    api.ClearBufferfv(GL_COLOR, 0, clearColor);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, exp.draw);
    api.Finish();
    const std::vector<GLenum> refErrors = captureErrors(api);
    if (!refErrors.empty()) { emitSetup("reference color clear errors=" + errorsText(refErrors)); return; }
    const ColorRead refRead = readColorAgainstTarget(p, target, targetBytes);
    if (!refRead.ok || refRead.matchingTarget != refRead.totalPixels) {
        emitSetup("reference color readback mismatch");
        return;
    }

    // Re-prefill, then named color clear.
    setBindings(api, exp.draw, exp.read);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    api.ClearBufferfv(GL_COLOR, 0, prefillColor);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, exp.draw);
    api.Finish();
    errors = captureErrors(api);
    if (!errors.empty()) { emitSetup("re-prefill errors=" + errorsText(errors)); return; }

    setBindings(api, exp.draw, exp.read);
    drainErrors(api);
    api.ClearNamedFramebufferfv(target.fbo, GL_COLOR, 0, clearColor);
    api.Finish();
    const std::vector<GLenum> namedErrors = captureErrors(api);
    GLint drawAfter = -1;
    GLint readAfter = -1;
    getBindings(api, drawAfter, readAfter);
    const bool bindingsPreserved =
        static_cast<GLuint>(drawAfter) == exp.draw && static_cast<GLuint>(readAfter) == exp.read;
    const ColorRead namedRead = readColorAgainstTarget(p, target, targetBytes);
    if (!namedRead.ok) { emitSetup("named color readback failed"); return; }
    bool sameAsReference = true;
    if (namedRead.pixels.size() != refRead.pixels.size()) {
        sameAsReference = false;
    } else {
        for (size_t i = 0; i < namedRead.pixels.size(); ++i) {
            if (namedRead.pixels[i] != refRead.pixels[i]) {
                sameAsReference = false;
                break;
            }
        }
    }
    const bool pass = namedErrors.empty() && bindingsPreserved && namedRead.matchingTarget == namedRead.totalPixels &&
                      sameAsReference;
    const std::string status = pass ? "PASS" : "DIVERGENT";
    std::ostringstream summary;
    summary << "named GL_COLOR clear: errors=[" << errorsText(namedErrors) << "] matchingTarget="
            << namedRead.matchingTarget << "/" << namedRead.totalPixels << " sameAsReference="
            << (sameAsReference ? "true" : "false") << " bindingsPreserved="
            << (bindingsPreserved ? "true" : "false");

    JsonObject o;
    o.str("id", id).str("op", "fv").str("buffer", "GL_COLOR");
    o.str("objectStyle", styleName(target.style)).str("format", formatName(target.format));
    o.num("width", target.width).num("height", target.height).str("binding", binding);
    o.boolean("driverDefect", status == "DIVERGENT").str("summary", summary.str());
    {
        JsonObject named;
        named.raw("errors", errorsJson(namedErrors));
        named.num("firstError", namedErrors.empty() ? 0 : static_cast<long long>(namedErrors.front()));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved);
        named.unum("matchingTarget", namedRead.matchingTarget).unum("totalPixels", namedRead.totalPixels);
        JsonObject first;
        first.num("r", namedRead.first[0]).num("g", namedRead.first[1]).num("b", namedRead.first[2]).num("a", namedRead.first[3]);
        named.raw("firstPixel", first.done());
        o.raw("named", named.done());
    }
    {
        JsonObject ref;
        ref.raw("errors", errorsJson(refErrors));
        ref.unum("matchingTarget", refRead.matchingTarget).unum("totalPixels", refRead.totalPixels);
        JsonObject first;
        first.num("r", refRead.first[0]).num("g", refRead.first[1]).num("b", refRead.first[2]).num("a", refRead.first[3]);
        ref.raw("firstPixel", first.done());
        o.raw("reference", ref.done());
    }
    p.emitJson(category, status, o);
}

// ---------------------------------------------------------------------------
// Case group 6: multisample (resolve via FBO blit, texture readback)
// ---------------------------------------------------------------------------
bool resolveAndReadMultisample(const Probe& p, GLuint msFbo, GLuint resolveDraw,
                               GLuint resolveRead, const Target& resolveTarget, ValueStats& outStats,
                               std::vector<GLenum>& errors, std::string& detail) {
    const Api& api = p.api;
    drainErrors(api);
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, msFbo);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, resolveTarget.fbo);
    if (!api.BlitFramebuffer) {
        detail = "glBlitFramebuffer unavailable";
        return false;
    }
    api.BlitFramebuffer(0, 0, resolveTarget.width, resolveTarget.height, 0, 0, resolveTarget.width,
                        resolveTarget.height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, resolveRead);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, resolveDraw);
    api.Finish();
    errors = captureErrors(api);
    if (!errors.empty()) {
        detail = "multisample resolve errors=" + errorsText(errors);
        return false;
    }
    std::vector<float> values;
    if (!readDepth(api, resolveTarget, values, errors)) {
        detail = "multisample readback errors=" + errorsText(errors);
        return false;
    }
    outStats = classifyFloats(values, 0.25f, 1.0f);
    return true;
}

void runMultisampleCase(Probe& p, bool dsaStyle) {
    const Api& api = p.api;
    const std::string style = dsaStyle ? "dsa_renderbuffer_multisample" : "classic_renderbuffer_multisample";
    const std::string id = std::string("multisample_fv_depth_") + (dsaStyle ? "dsa" : "classic") + "_64x64_unbound_other";
    const std::string category = "multisample";
    auto emitSkip = [&](const std::string& reason) {
        p.emitSkipped(category, id, "fv", style, "D24", 64, 64, reason);
    };
    if (p.maxSamples < 2) {
        emitSkip("multisample unsupported: GL_MAX_SAMPLES=" + std::to_string(p.maxSamples));
        return;
    }
    if (!api.CreateRenderbuffers || !api.NamedFramebufferRenderbuffer || !api.NamedRenderbufferStorageMultisample ||
        !api.GenRenderbuffers || !api.BindRenderbuffer || !api.RenderbufferStorageMultisample ||
        !api.FramebufferRenderbuffer || !api.BlitFramebuffer || !api.DeleteRenderbuffers) {
        emitSkip("multisample/required renderbuffer or blit entry points unavailable");
        return;
    }
    const GLsizei samples = std::min<GLsizei>(4, p.maxSamples);
    GLuint msFbo = 0;
    GLuint msRb = 0;
    Target resolveTarget;
    std::string failure;
    if (!createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::D24, 64, 64, resolveTarget, failure)) {
        emitSkip("resolve target creation failed: " + failure);
        return;
    }
    drainErrors(api);
    if (dsaStyle) {
        api.CreateRenderbuffers(1, &msRb);
        api.NamedRenderbufferStorageMultisample(msRb, samples, GL_DEPTH_COMPONENT24, 64, 64);
        api.CreateFramebuffers(1, &msFbo);
        api.NamedFramebufferRenderbuffer(msFbo, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, msRb);
        api.NamedFramebufferDrawBuffers(msFbo, 0, nullptr);
    } else {
        GLint prevDraw = 0;
        GLint prevRb = 0;
        api.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
        api.GetIntegerv(0x8CA7 /* GL_RENDERBUFFER_BINDING */, &prevRb);
        api.GenRenderbuffers(1, &msRb);
        api.BindRenderbuffer(GL_RENDERBUFFER, msRb);
        api.RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, 64, 64);
        api.GenFramebuffers(1, &msFbo);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, msFbo);
        api.FramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, msRb);
        api.DrawBuffers(0, nullptr);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw));
        api.BindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(prevRb));
    }
    const GLenum msStatus = api.CheckNamedFramebufferStatus(msFbo, GL_FRAMEBUFFER);
    const std::vector<GLenum> createErrors = captureErrors(api);
    if (msStatus != GL_FRAMEBUFFER_COMPLETE || !createErrors.empty()) {
        std::ostringstream os;
        os << "multisample depth FBO unavailable: status=" << msStatus << "(" << framebufferStatusName(msStatus)
           << ") samples=" << samples << " errors=" << errorsText(createErrors);
        emitSkip(os.str());
        api.DeleteFramebuffers(1, &msFbo);
        api.DeleteRenderbuffers(1, &msRb);
        destroyTarget(api, resolveTarget);
        return;
    }

    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    auto emitSetup = [&](const std::string& reason) {
        p.emitSetupError(category, id, "fv", style, "D24", 64, 64, reason);
    };
    auto prefillMs = [&](std::vector<GLenum>& errs) {
        setBindings(api, msFbo, expectedRead);
        float v = 0.25f;
        api.ClearBufferfv(GL_DEPTH, 0, &v);
        setBindings(api, expectedDraw, expectedRead);
        api.Finish();
        errs = captureErrors(api);
    };

    std::vector<GLenum> errors;
    drainErrors(api);
    prefillMs(errors);
    if (!errors.empty()) { emitSetup("ms prefill errors=" + errorsText(errors)); return; }

    // Reference: bind ms FBO + clearBufferfv, resolve & read.
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, msFbo);
    float one = 1.0f;
    api.ClearBufferfv(GL_DEPTH, 0, &one);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
    api.Finish();
    const std::vector<GLenum> refClearErrors = captureErrors(api);
    if (!refClearErrors.empty()) { emitSetup("ms reference clear errors=" + errorsText(refClearErrors)); return; }
    ValueStats refStats;
    std::vector<GLenum> resolveErrors;
    std::string detail;
    if (!resolveAndReadMultisample(p, msFbo, expectedDraw, expectedRead, resolveTarget, refStats,
                                   resolveErrors, detail) ||
        refStats.atTarget != refStats.total) {
        // Some drivers do not support multisample depth resolve; record skip if GL error.
        if (!resolveErrors.empty()) {
            emitSkip("multisample reference resolve unsupported: " + detail);
        } else {
            emitSetup("multisample reference mismatch: " + detail);
        }
        api.DeleteFramebuffers(1, &msFbo);
        api.DeleteRenderbuffers(1, &msRb);
        destroyTarget(api, resolveTarget);
        return;
    }

    // Re-prefill ms FBO, then named clear while unbound.
    drainErrors(api);
    prefillMs(errors);
    if (!errors.empty()) { emitSetup("ms re-prefill errors=" + errorsText(errors)); return; }
    setBindings(api, expectedDraw, expectedRead);
    drainErrors(api);
    api.ClearNamedFramebufferfv(msFbo, GL_DEPTH, 0, &one);
    api.Finish();
    const std::vector<GLenum> namedErrors = captureErrors(api);
    GLint drawAfter = -1;
    GLint readAfter = -1;
    getBindings(api, drawAfter, readAfter);
    const bool bindingsPreserved =
        static_cast<GLuint>(drawAfter) == expectedDraw && static_cast<GLuint>(readAfter) == expectedRead;
    ValueStats namedStats;
    resolveErrors.clear();
    detail.clear();
    if (!resolveAndReadMultisample(p, msFbo, expectedDraw, expectedRead, resolveTarget, namedStats,
                                   resolveErrors, detail)) {
        emitSkip("multisample named resolve unsupported after prefill verification: " + detail);
        api.DeleteFramebuffers(1, &msFbo);
        api.DeleteRenderbuffers(1, &msRb);
        destroyTarget(api, resolveTarget);
        return;
    }
    const bool pass = namedErrors.empty() && bindingsPreserved && namedStats.atTarget == namedStats.total;
    const bool silentNoOp = namedErrors.empty() && bindingsPreserved && namedStats.atPrefill == namedStats.total &&
                            namedStats.atTarget != namedStats.total;
    const std::string status = pass ? "PASS" : "DIVERGENT";
    std::ostringstream summary;
    summary << "multisample (samples=" << samples << ") named depth clear unbound: errors=[" << errorsText(namedErrors)
            << "] atTarget=" << namedStats.atTarget << "/" << namedStats.total << " atPrefill="
            << namedStats.atPrefill << " bindingsPreserved=" << (bindingsPreserved ? "true" : "false");
    JsonObject o;
    o.str("id", id).str("op", "fv").str("buffer", "GL_DEPTH");
    o.str("objectStyle", style).str("format", "D24").num("width", 64).num("height", 64);
    o.str("binding", "unbound_other").num("samples", samples);
    o.boolean("driverDefect", status == "DIVERGENT").str("summary", summary.str());
    JsonObject named;
    named.raw("errors", errorsJson(namedErrors));
    named.num("firstError", namedErrors.empty() ? 0 : static_cast<long long>(namedErrors.front()));
    named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
    named.boolean("bindingsPreserved", bindingsPreserved).raw("depth", statsJson(namedStats));
    o.raw("named", named.done());
    JsonObject ref;
    ref.raw("errors", errorsJson(refClearErrors)).raw("depth", statsJson(refStats));
    o.raw("reference", ref.done());
    p.emitJson(category, status, o);
    (void)silentNoOp;

    setBindings(api, p.otherDraw.fbo, p.otherRead.fbo);
    api.DeleteFramebuffers(1, &msFbo);
    api.DeleteRenderbuffers(1, &msRb);
    destroyTarget(api, resolveTarget);
    drainErrors(api);
}

// ---------------------------------------------------------------------------
// Case group 7: zero FBO behavior (never reads back default framebuffer)
// ---------------------------------------------------------------------------
void runZeroFboCases(Probe& p, const Target& workDepth) {
    const Api& api = p.api;
    const GLuint expectedDraw = p.otherDraw.fbo;
    const GLuint expectedRead = p.otherRead.fbo;
    (void)workDepth;

    // A. Valid depth clear on default framebuffer: error/binding only, no readback.
    {
        const std::string id = "zero_fbo_valid_fv_depth_no_readback";
        const std::string category = "zero_fbo";
        std::vector<GLenum> errors;
        std::vector<GLenum> refErrors;
        setBindings(api, expectedDraw, expectedRead);
        drainErrors(api);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(0, GL_DEPTH, 0, &one);
        api.Finish();
        const std::vector<GLenum> namedErrors = captureErrors(api);
        GLint drawAfter = -1;
        GLint readAfter = -1;
        getBindings(api, drawAfter, readAfter);
        const bool bindingsPreserved =
            static_cast<GLuint>(drawAfter) == expectedDraw && static_cast<GLuint>(readAfter) == expectedRead;

        drainErrors(api);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        api.ClearBufferfv(GL_DEPTH, 0, &one);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
        setBindings(api, expectedDraw, expectedRead);
        api.Finish();
        refErrors = captureErrors(api);
        const bool pass = namedErrors.empty() && refErrors.empty() && bindingsPreserved;
        const std::string status = pass ? "PASS" : "DIVERGENT";
        JsonObject o;
        o.str("id", id).str("op", "fv").str("buffer", "GL_DEPTH");
        o.str("objectStyle", "default_framebuffer").str("format", "default").num("width", 0).num("height", 0);
        o.boolean("driverDefect", status == "DIVERGENT");
        o.boolean("contentValidated", false);
        o.str("contentNote", "default framebuffer readback (glReadPixels) is prohibited on driver 8991; validated error and binding state only");
        o.str("summary", std::string("named fv depth clear on zero FBO: errors=[") + errorsText(namedErrors) +
                             "] refErrors=[" + errorsText(refErrors) + "] bindingsPreserved=" +
                             (bindingsPreserved ? "true" : "false") + " (content not validated by design)");
        JsonObject named;
        named.raw("errors", errorsJson(namedErrors));
        named.num("firstError", namedErrors.empty() ? 0 : static_cast<long long>(namedErrors.front()));
        named.num("drawBindingAfter", drawAfter).num("readBindingAfter", readAfter);
        named.boolean("bindingsPreserved", bindingsPreserved);
        o.raw("named", named.done());
        JsonObject ref;
        ref.raw("errors", errorsJson(refErrors));
        o.raw("reference", ref.done());
        p.emitJson(category, status, o);
    }

    // B. Zero FBO with invalid drawbuffer; reference bind 0 + glClearBufferfv(drawbuffer=1).
    {
        const std::string id = "zero_fbo_invalid_drawbuffer_fv_depth";
        const std::string category = "zero_fbo";
        drainErrors(api);
        setBindings(api, expectedDraw, expectedRead);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(0, GL_DEPTH, 1, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;
        drainErrors(api);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        api.ClearBufferfv(GL_DEPTH, 1, &one);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
        setBindings(api, expectedDraw, expectedRead);
        api.Finish();
        obs.referenceErrors = captureErrors(api);
        emitErrorCase(p, id, category, "fv", "default_framebuffer", "default", 0, 0,
                      "named fv GL_DEPTH drawbuffer=1 on zero FBO, differential vs bind 0 + glClearBufferfv",
                      {GL_INVALID_VALUE}, obs, false);
    }

    // C. Zero FBO with invalid enum GL_STENCIL for fv.
    {
        const std::string id = "zero_fbo_invalid_enum_fv_stencil";
        const std::string category = "zero_fbo";
        drainErrors(api);
        setBindings(api, expectedDraw, expectedRead);
        float one = 1.0f;
        api.ClearNamedFramebufferfv(0, GL_STENCIL, 0, &one);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;
        drainErrors(api);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        api.ClearBufferfv(GL_STENCIL, 0, &one);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
        setBindings(api, expectedDraw, expectedRead);
        api.Finish();
        obs.referenceErrors = captureErrors(api);
        emitErrorCase(p, id, category, "fv", "default_framebuffer", "default", 0, 0,
                      "named fv GL_STENCIL on zero FBO, differential vs bind 0 + glClearBufferfv",
                      {GL_INVALID_ENUM}, obs, false);
    }

    // D. Zero FBO with invalid enum GL_COLOR for fi.
    {
        const std::string id = "zero_fbo_invalid_enum_fi_color";
        const std::string category = "zero_fbo";
        drainErrors(api);
        setBindings(api, expectedDraw, expectedRead);
        api.ClearNamedFramebufferfi(0, GL_COLOR, 0, 1.0f, 0);
        api.Finish();
        ErrorObservation obs;
        obs.namedErrors = captureErrors(api);
        getBindings(api, obs.drawAfter, obs.readAfter);
        obs.bindingsPreserved = static_cast<GLuint>(obs.drawAfter) == expectedDraw &&
                                static_cast<GLuint>(obs.readAfter) == expectedRead;
        drainErrors(api);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        api.ClearBufferfi(GL_COLOR, 0, 1.0f, 0);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, expectedDraw);
        setBindings(api, expectedDraw, expectedRead);
        api.Finish();
        obs.referenceErrors = captureErrors(api);
        emitErrorCase(p, id, category, "fi", "default_framebuffer", "default", 0, 0,
                      "named fi GL_COLOR on zero FBO, differential vs bind 0 + glClearBufferfi",
                      {GL_INVALID_ENUM}, obs, false);
    }
}

// ---------------------------------------------------------------------------
// Output
// ---------------------------------------------------------------------------
std::string buildOutputJson(const Probe& p, bool probeComplete) {
    std::ostringstream os;
    os << "{\n";
    os << "  \"tool\": \"arcgl-probe-dsa-semantics\",\n";
    os << "  \"schema\": \"arcgl.probe.dsa_semantics.v1\",\n";
    os << "  \"vendor\": \"" << jsonString(p.vendor) << "\",\n";
    os << "  \"renderer\": \"" << jsonString(p.renderer) << "\",\n";
    os << "  \"version\": \"" << jsonString(p.version) << "\",\n";
    os << "  \"context\": {\"requestedMajor\": " << p.requestedMajor
       << ", \"requestedMinor\": " << p.requestedMinor << ", \"actualMajor\": " << p.actualMajor
       << ", \"actualMinor\": " << p.actualMinor << "},\n";
    os << "  \"limits\": {\"maxSamples\": " << p.maxSamples << ", \"maxDrawBuffers\": " << p.maxDrawBuffers
       << ", \"maxColorAttachments\": " << p.maxColorAttachments << "},\n";
    os << "  \"summary\": {\"complete\": " << (probeComplete ? "true" : "false") << ", \"total\": " << p.total
       << ", \"conformant\": " << p.conformant << ", \"divergent\": " << p.divergent
       << ", \"skipped\": " << p.skipped << ", \"setupErrors\": " << p.setupErrors << ", \"byCategory\": {";
    bool firstCat = true;
    for (const auto& cat : p.categoryCounts) {
        if (!firstCat) os << ", ";
        firstCat = false;
        os << "\"" << jsonString(cat.first) << "\": {";
        bool firstStatus = true;
        for (const auto& st : cat.second) {
            if (!firstStatus) os << ", ";
            firstStatus = false;
            os << "\"" << jsonString(st.first) << "\": " << st.second;
        }
        os << "}";
    }
    os << "}},\n";
    os << "  \"cases\": [\n";
    for (size_t i = 0; i < p.cases.size(); ++i) {
        os << "    " << p.cases[i];
        if (i + 1 < p.cases.size()) os << ",";
        os << "\n";
    }
    os << "  ]\n";
    os << "}\n";
    return os.str();
}

}  // namespace

int main(int argc, char** argv) {
    int requestedMajor = 4;
    int requestedMinor = 6;
    std::string outputPath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--output" && i + 1 < argc) {
            outputPath = argv[++i];
        } else if (arg == "--major" && i + 1 < argc) {
            requestedMajor = std::atoi(argv[++i]);
        } else if (arg == "--minor" && i + 1 < argc) {
            requestedMinor = std::atoi(argv[++i]);
        } else if (arg == "--help") {
            std::printf("usage: arcgl_probe_dsa_semantics [--output file.json] [--major N --minor N]\n");
            return 0;
        }
    }

    Context ctx;
    if (!createContext(ctx, requestedMajor, requestedMinor)) {
        std::fprintf(stderr, "SKIP: hardware OpenGL context unavailable\n");
        destroyContext(ctx);
        return 77;
    }
    Api api;
    if (!loadApi(api, ctx.glModule)) {
        std::fprintf(stderr, "SKIP: required GL 4.5/DSA entry points missing\n");
        destroyContext(ctx);
        return 77;
    }

    Probe p{api};
    p.requestedMajor = requestedMajor;
    p.requestedMinor = requestedMinor;
    p.vendor = glString(api, GL_VENDOR);
    p.renderer = glString(api, GL_RENDERER);
    p.version = glString(api, GL_VERSION);
    GLint actualMajor = 0;
    GLint actualMinor = 0;
    api.GetIntegerv(GL_MAJOR_VERSION, &actualMajor);
    api.GetIntegerv(GL_MINOR_VERSION, &actualMinor);
    p.actualMajor = actualMajor;
    p.actualMinor = actualMinor;
    api.GetIntegerv(GL_MAX_SAMPLES, &p.maxSamples);
    api.GetIntegerv(GL_MAX_DRAW_BUFFERS, &p.maxDrawBuffers);
    api.GetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &p.maxColorAttachments);

    if (p.vendor.find("Microsoft") != std::string::npos || p.renderer.find("GDI Generic") != std::string::npos ||
        p.renderer.find("WARP") != std::string::npos || p.renderer.find("llvmpipe") != std::string::npos ||
        p.renderer.find("SwiftShader") != std::string::npos) {
        JsonObject o;
        o.str("reason", "software renderer rejected").str("vendor", p.vendor).str("renderer", p.renderer);
        p.addCase("environment", "SKIPPED", o.done());
        const std::string json = buildOutputJson(p, false);
        if (!outputPath.empty()) {
            std::ofstream out(outputPath, std::ios::binary);
            out << json;
        } else {
            std::cout << json;
        }
        destroyContext(ctx);
        return 77;
    }

    std::string otherFailure;
    if (!createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::RGBA8, 64, 64, p.otherDraw, otherFailure) ||
        !createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::RGBA8, 64, 64, p.otherRead, otherFailure)) {
        p.emitSetupError("environment", "probe_setup_other_fbos", "setup", "dsa_immutable", "RGBA8", 64, 64,
                         "could not create auxiliary FBOs: " + otherFailure);
        const std::string json = buildOutputJson(p, false);
        if (!outputPath.empty()) {
            std::ofstream out(outputPath, std::ios::binary);
            out << json;
        } else {
            std::cout << json;
        }
        destroyTarget(api, p.otherDraw);
        destroyTarget(api, p.otherRead);
        destroyContext(ctx);
        return 1;
    }

    // 1. Main depth/iv/fi matrix (DSA immutable vs classic/mutable).
    runDepthMatrix(p);

    // Shared behavior targets (DSA immutable depth / depth-stencil / color).
    Target depthTarget;
    Target dsTarget;
    Target colorTarget;
    std::string failure;
    if (createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::D24, 64, 64, depthTarget, failure)) {
        runScissorCase(p, depthTarget);
        runDepthMaskCase(p, depthTarget);
        runClampCase(p, depthTarget, "float_clamp_high_fv_depth_dsa_64x64", 0.25f, 2.0f);
        runClampCase(p, depthTarget, "float_clamp_low_fv_depth_dsa_64x64", 0.75f, -1.0f);
        runPreExistingErrorCases(p, depthTarget);
        runInvalidTargetCases(p, depthTarget);
        runZeroFboCases(p, depthTarget);
    } else {
        p.emitSetupError("environment", "probe_setup_depth_target", "setup", "dsa_immutable", "D24", 64, 64,
                         "could not create shared depth target: " + failure);
    }
    if (createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::D24S8, 64, 64, dsTarget, failure)) {
        if (depthTarget.complete) {
            runInvalidArgumentGroup(p, depthTarget, dsTarget);
        } else {
            p.emitSetupError("invalid_arguments", "invalid_arguments_skipped", "setup", "dsa_immutable", "D24S8", 64,
                             64, "shared depth target unavailable");
        }
    } else {
        p.emitSetupError("environment", "probe_setup_ds_target", "setup", "dsa_immutable", "D24S8", 64, 64,
                         "could not create shared depth-stencil target: " + failure);
    }
    if (createTarget(api, ObjectStyle::DsaImmutable, TargetFormat::RGBA8, 64, 64, colorTarget, failure)) {
        runColorCase(p, colorTarget, "unbound_default");
        runColorCase(p, colorTarget, "unbound_other");
        runColorCase(p, colorTarget, "bound");
        destroyTarget(api, colorTarget);
    } else {
        for (const char* binding : {"unbound_default", "unbound_other", "bound"}) {
            p.emitSkipped("color_fv_matrix", std::string("color_fv_RGBA8_dsa_immutable_64x64_") + binding, "fv",
                          "dsa_immutable", "RGBA8", 64, 64, "color target creation failed: " + failure);
        }
    }
    Target classicColor;
    if (createTarget(api, ObjectStyle::ClassicMutable, TargetFormat::RGBA8, 64, 64, classicColor, failure)) {
        runColorCase(p, classicColor, "unbound_other");
        destroyTarget(api, classicColor);
    } else {
        p.emitSkipped("color_fv_matrix", "color_fv_RGBA8_classic_mutable_64x64_unbound_other", "fv",
                      "classic_mutable", "RGBA8", 64, 64, "classic color target creation failed: " + failure);
    }

    // 2. Multisample cases (skipped with reason when unsupported).
    runMultisampleCase(p, true);
    runMultisampleCase(p, false);

    // Restore default bindings and verify clean error queue.
    setBindings(api, 0, 0);
    drainErrors(api);
    destroyTarget(api, depthTarget);
    destroyTarget(api, dsTarget);
    destroyTarget(api, p.otherDraw);
    destroyTarget(api, p.otherRead);

    const std::string json = buildOutputJson(p, true);
    if (!outputPath.empty()) {
        std::ofstream out(outputPath, std::ios::binary);
        if (!out) {
            std::fprintf(stderr, "could not open output path: %s\n", outputPath.c_str());
            destroyContext(ctx);
            return 3;
        }
        out << json;
    } else {
        std::fwrite(json.data(), 1, json.size(), stdout);
    }
    destroyContext(ctx);
    return p.setupErrors == 0 ? 0 : 4;
}
