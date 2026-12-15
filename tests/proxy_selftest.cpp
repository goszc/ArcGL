// ArcGL proxy self-test: exercises the real arcgl_gl.dll wrapper against the
// genuine system OpenGL runtime. Exits 77 (skip) when no hardware GL 3.3+ /
// DSA context is available (for example headless cloud CI).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "core/gl_types.h"

namespace {

using namespace arcgl;

constexpr GLenum kDepthComponent24 = 0x81A6;
constexpr GLenum kDepthAttachment = 0x8D00;
constexpr GLenum kFramebufferComplete = 0x8CD5;
constexpr GLenum kNearest = 0x2600;
constexpr GLenum kTextureMinFilter = 0x2801;
constexpr GLenum kTextureMagFilter = 0x2800;
constexpr GLenum kTexture2D = 0x0DE1;
constexpr GLenum kDepthComponent = 0x1902;
constexpr GLenum kFloat = 0x1406;
constexpr GLenum kScissorTest = 0x0C11;
constexpr GLenum kDepth24Stencil8 = 0x88F0;
constexpr GLenum kDepthStencilAttachment = 0x821A;
constexpr GLenum kStencilIndex = 0x1901;
constexpr GLenum kUnsignedByte = 0x1401;
constexpr GLenum kInvalidEnum = 0x0500;
constexpr int kSkipReturnCode = 77;

int g_failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    } else {
        std::printf("PASS: %s\n", message);
    }
}

struct Api {
    PfnGetString getString = nullptr;
    PfnGetIntegerv getIntegerv = nullptr;
    PfnIsFramebuffer isFramebuffer = nullptr;
    PfnBindFramebuffer bindFramebuffer = nullptr;
    PfnClearBufferfv clearBufferfv = nullptr;
    void (APIENTRY* createTextures)(GLenum, GLsizei, GLuint*) = nullptr;
    void (APIENTRY* textureStorage2D)(GLuint, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* textureParameteri)(GLuint, GLenum, GLint) = nullptr;
    void (APIENTRY* createFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* deleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* deleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* namedFramebufferTexture)(GLuint, GLenum, GLuint, GLint) = nullptr;
    GLenum (APIENTRY* checkNamedFramebufferStatus)(GLuint, GLenum) = nullptr;
    void (APIENTRY* getTextureImage)(GLuint, GLint, GLenum, GLenum, GLsizei, void*) = nullptr;
    void (APIENTRY* getTexImage)(GLenum, GLint, GLenum, GLenum, void*) = nullptr;
    void (APIENTRY* bindTexture)(GLenum, GLuint) = nullptr;
    void (APIENTRY* finish)() = nullptr;
    GLenum (APIENTRY* getError)() = nullptr;
    void (APIENTRY* depthMask)(GLboolean) = nullptr;
    void (APIENTRY* enable)(GLenum) = nullptr;
    void (APIENTRY* disable)(GLenum) = nullptr;
    void (APIENTRY* scissor)(GLint, GLint, GLsizei, GLsizei) = nullptr;
};

struct Context {
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    HMODULE system_opengl = nullptr;
    PROC (WINAPI* system_get_proc)(LPCSTR) = nullptr;
};

std::wstring exeDirectory() {
    wchar_t buffer[MAX_PATH * 4]{};
    const DWORD len = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    if (len == 0 || len >= std::size(buffer)) return L".\\";
    return std::filesystem::path(buffer).parent_path().wstring();
}

std::string wideToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, out.data(), size, nullptr, nullptr);
    return out;
}

void ensureEnvironmentDefault(const wchar_t* name, const std::wstring& value) {
    if (GetEnvironmentVariableW(name, nullptr, 0) != 0) return;
    SetEnvironmentVariableW(name, value.c_str());
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool isBadProc(PROC proc) {
    const auto value = reinterpret_cast<std::intptr_t>(proc);
    return value == 0 || value == 1 || value == 2 || value == 3 || value == -1;
}

PROC realProc(const Context& ctx, const char* name) {
    PROC proc = ctx.system_get_proc(name);
    if (!isBadProc(proc)) return proc;
    proc = GetProcAddress(ctx.system_opengl, name);
    return isBadProc(proc) ? nullptr : proc;
}

bool createContext(Context& ctx, std::string& skip_reason) {
    WNDCLASSW wc{};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ArcGLProxySelfTestWindow";
    RegisterClassW(&wc);
    ctx.window = CreateWindowExW(0, wc.lpszClassName, L"ArcGL proxy self-test", WS_POPUP, 0, 0,
                                 96, 96, nullptr, nullptr, wc.hInstance, nullptr);
    if (!ctx.window) {
        skip_reason = "CreateWindowExW failed";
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
    pfd.iLayerType = PFD_MAIN_PLANE;
    const int format = ChoosePixelFormat(ctx.dc, &pfd);
    if (format == 0 || !SetPixelFormat(ctx.dc, format, &pfd)) {
        skip_reason = "SetPixelFormat failed";
        return false;
    }
    HGLRC legacy = wglCreateContext(ctx.dc);
    if (!legacy || !wglMakeCurrent(ctx.dc, legacy)) {
        skip_reason = "wglCreateContext failed";
        return false;
    }
    ctx.system_opengl = GetModuleHandleW(L"opengl32.dll");
    ctx.system_get_proc = reinterpret_cast<PROC(WINAPI*)(LPCSTR)>(
        GetProcAddress(ctx.system_opengl, "wglGetProcAddress"));
    if (!ctx.system_get_proc) {
        skip_reason = "system wglGetProcAddress missing";
        return false;
    }
    auto create_attribs = reinterpret_cast<HGLRC(WINAPI*)(HDC, HGLRC, const int*)>(
        ctx.system_get_proc("wglCreateContextAttribsARB"));
    if (!create_attribs) {
        skip_reason = "wglCreateContextAttribsARB unavailable (no hardware GL 3.3)";
        return false;
    }
    const int attribs[] = {
        0x2091, 3,        // WGL_CONTEXT_MAJOR_VERSION_ARB
        0x2092, 3,        // WGL_CONTEXT_MINOR_VERSION_ARB
        0x9126, 0x00001,  // WGL_CONTEXT_PROFILE_MASK_ARB, CORE_PROFILE_BIT
        0
    };
    HGLRC core = create_attribs(ctx.dc, nullptr, attribs);
    if (!core) {
        skip_reason = "GL 3.3 core context creation failed";
        return false;
    }
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(legacy);
    if (!wglMakeCurrent(ctx.dc, core)) {
        wglDeleteContext(core);
        skip_reason = "glMakeCurrent core failed";
        return false;
    }
    ctx.rc = core;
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
}

template <typename T>
T loadProc(const Context& ctx, const char* name) {
    return reinterpret_cast<T>(realProc(ctx, name));
}

std::string glString(const Api& api, GLenum name) {
    if (!api.getString) return {};
    const GLubyte* value = api.getString(name);
    return value ? reinterpret_cast<const char*>(value) : "";
}

GLenum drainErrors(const Api& api) {
    GLenum last = kGlNoError;
    for (int i = 0; i < 32; ++i) {
        const GLenum e = api.getError();
        if (e == kGlNoError) break;
        last = e;
    }
    return last;
}

struct Target {
    GLuint texture = 0;
    GLuint fbo = 0;
    int width = 0;
    int height = 0;
};

bool createDepthTarget(const Api& api, int width, int height, Target& target) {
    api.createTextures(kTexture2D, 1, &target.texture);
    api.textureParameteri(target.texture, kTextureMinFilter, kNearest);
    api.textureParameteri(target.texture, kTextureMagFilter, kNearest);
    api.textureStorage2D(target.texture, 1, kDepthComponent24, width, height);
    api.createFramebuffers(1, &target.fbo);
    api.namedFramebufferTexture(target.fbo, kDepthAttachment, target.texture, 0);
    const GLenum status = api.checkNamedFramebufferStatus(target.fbo, kGlFramebuffer);
    target.width = width;
    target.height = height;
    return status == kFramebufferComplete && drainErrors(api) == kGlNoError;
}

void destroyTarget(const Api& api, Target& target) {
    if (target.fbo) api.deleteFramebuffers(1, &target.fbo);
    if (target.texture) api.deleteTextures(1, &target.texture);
    target = {};
}

void prefillDepth(const Api& api, const Target& target, GLuint draw_fbo, float depth) {
    api.bindFramebuffer(kGlDrawFramebuffer, target.fbo);
    api.clearBufferfv(kGlDepth, 0, &depth);
    api.bindFramebuffer(kGlDrawFramebuffer, draw_fbo);
    api.finish();
}

bool readDepth(const Api& api, const Target& target, std::vector<float>& values) {
    values.assign(static_cast<size_t>(target.width) * target.height, -42.0f);
    if (api.getTextureImage) {
        api.getTextureImage(target.texture, 0, kDepthComponent, kFloat,
                            static_cast<GLsizei>(values.size() * sizeof(float)), values.data());
    } else if (api.getTexImage) {
        api.bindTexture(kTexture2D, target.texture);
        api.getTexImage(kTexture2D, 0, kDepthComponent, kFloat, values.data());
        api.bindTexture(kTexture2D, 0);
    } else {
        return false;
    }
    return api.getError() == kGlNoError;
}

size_t countValue(const std::vector<float>& values, float expected) {
    size_t count = 0;
    for (float v : values) {
        if (std::fabs(v - expected) < 1e-4f) ++count;
    }
    return count;
}

bool allValue(const std::vector<float>& values, float expected) {
    return countValue(values, expected) == values.size();
}

bool loadApi(const Context& ctx, Api& api) {
    api.getString = loadProc<PfnGetString>(ctx, "glGetString");
    api.getIntegerv = loadProc<PfnGetIntegerv>(ctx, "glGetIntegerv");
    api.isFramebuffer = loadProc<PfnIsFramebuffer>(ctx, "glIsFramebuffer");
    api.bindFramebuffer = loadProc<PfnBindFramebuffer>(ctx, "glBindFramebuffer");
    api.clearBufferfv = loadProc<PfnClearBufferfv>(ctx, "glClearBufferfv");
    api.createTextures = loadProc<decltype(api.createTextures)>(ctx, "glCreateTextures");
    api.textureStorage2D = loadProc<decltype(api.textureStorage2D)>(ctx, "glTextureStorage2D");
    api.textureParameteri = loadProc<decltype(api.textureParameteri)>(ctx, "glTextureParameteri");
    api.createFramebuffers = loadProc<decltype(api.createFramebuffers)>(ctx, "glCreateFramebuffers");
    api.deleteFramebuffers = loadProc<decltype(api.deleteFramebuffers)>(ctx, "glDeleteFramebuffers");
    api.deleteTextures = loadProc<decltype(api.deleteTextures)>(ctx, "glDeleteTextures");
    api.namedFramebufferTexture = loadProc<decltype(api.namedFramebufferTexture)>(ctx, "glNamedFramebufferTexture");
    api.checkNamedFramebufferStatus =
        loadProc<decltype(api.checkNamedFramebufferStatus)>(ctx, "glCheckNamedFramebufferStatus");
    api.getTextureImage = loadProc<decltype(api.getTextureImage)>(ctx, "glGetTextureImage");
    api.getTexImage = loadProc<decltype(api.getTexImage)>(ctx, "glGetTexImage");
    api.bindTexture = loadProc<decltype(api.bindTexture)>(ctx, "glBindTexture");
    api.finish = loadProc<decltype(api.finish)>(ctx, "glFinish");
    api.getError = loadProc<decltype(api.getError)>(ctx, "glGetError");
    api.depthMask = loadProc<decltype(api.depthMask)>(ctx, "glDepthMask");
    api.enable = loadProc<decltype(api.enable)>(ctx, "glEnable");
    api.disable = loadProc<decltype(api.disable)>(ctx, "glDisable");
    api.scissor = loadProc<decltype(api.scissor)>(ctx, "glScissor");
    return api.getString && api.getIntegerv && api.isFramebuffer && api.bindFramebuffer &&
           api.clearBufferfv && api.createTextures && api.textureStorage2D && api.textureParameteri &&
           api.createFramebuffers && api.deleteFramebuffers && api.deleteTextures &&
           api.namedFramebufferTexture && api.checkNamedFramebufferStatus && api.bindTexture &&
           api.finish && api.getError && api.depthMask && api.enable && api.disable && api.scissor &&
           (api.getTextureImage || api.getTexImage);
}

}  // namespace

int main(int argc, char** argv) {
    const bool safe_mode_test = argc > 1 && std::strcmp(argv[1], "--safe-mode") == 0;

    const std::wstring dir = exeDirectory();
    const std::wstring proxy_path = (std::filesystem::path(dir) / L"arcgl_gl.dll").wstring();
    const std::wstring missing_cfg = (std::filesystem::path(dir) / L"arcgl_selftest_missing.cfg").wstring();
    ensureEnvironmentDefault(L"ARCGL_CONFIG", missing_cfg);
    ensureEnvironmentDefault(L"ARCGL_LOG_FILE", L"off");
    if (!safe_mode_test) {
        ensureEnvironmentDefault(L"ARCGL_FRAMEBUFFER_CLEAR_WORKAROUND", L"on");
    }

    Context ctx;
    std::string skip_reason;
    if (!createContext(ctx, skip_reason)) {
        std::printf("SKIP: %s\n", skip_reason.c_str());
        destroyContext(ctx);
        return kSkipReturnCode;
    }

    HMODULE proxy = LoadLibraryW(proxy_path.c_str());
    if (!proxy) {
        std::fprintf(stderr, "FAIL: LoadLibraryW(%s) error=%lu\n", wideToUtf8(proxy_path).c_str(),
                     GetLastError());
        destroyContext(ctx);
        return 1;
    }
    using ProxyGetProcFn = PROC(WINAPI*)(LPCSTR);
    auto proxy_get_proc = reinterpret_cast<ProxyGetProcFn>(GetProcAddress(proxy, "wglGetProcAddress"));
    if (!proxy_get_proc) {
        std::fprintf(stderr, "FAIL: proxy wglGetProcAddress export missing\n");
        FreeLibrary(proxy);
        destroyContext(ctx);
        return 1;
    }

    Api api;
    if (!loadApi(ctx, api)) {
        std::printf("SKIP: required GL 3.3+/DSA setup entry points missing\n");
        FreeLibrary(proxy);
        destroyContext(ctx);
        return kSkipReturnCode;
    }

    const std::string vendor = glString(api, kGlVendor);
    const std::string renderer = glString(api, kGlRenderer);
    const std::string version = glString(api, kGlVersion);
    std::printf("GL vendor: %s\nGL renderer: %s\nGL version: %s\n", vendor.c_str(), renderer.c_str(),
                version.c_str());
    if (vendor.find("Microsoft") != std::string::npos || renderer.find("GDI Generic") != std::string::npos ||
        renderer.find("WARP") != std::string::npos || renderer.find("llvmpipe") != std::string::npos ||
        renderer.find("SwiftShader") != std::string::npos) {
        std::printf("SKIP: software renderer rejected\n");
        FreeLibrary(proxy);
        destroyContext(ctx);
        return kSkipReturnCode;
    }

    PROC real_named_fv = realProc(ctx, "glClearNamedFramebufferfv");
    PROC proxy_named_fv = proxy_get_proc("glClearNamedFramebufferfv");
    PROC real_create_fbos = realProc(ctx, "glCreateFramebuffers");
    PROC proxy_create_fbos = proxy_get_proc("glCreateFramebuffers");
    check(real_named_fv != nullptr, "real glClearNamedFramebufferfv resolved");
    check(proxy_create_fbos == real_create_fbos, "non-wrapped function resolves identically");

    if (safe_mode_test) {
        check(proxy_named_fv == real_named_fv, "safe mode returns genuine named-clear pointer");
        FreeLibrary(proxy);
        destroyContext(ctx);
        if (g_failures != 0) {
            std::fprintf(stderr, "proxy safe-mode self-test: %d failure(s)\n", g_failures);
            return 1;
        }
        std::printf("arcgl_proxy_selftest (safe mode): PASS\n");
        return 0;
    }

    check(proxy_named_fv != nullptr && proxy_named_fv != real_named_fv,
          "workaround wrapper installed instead of genuine pointer");
    if (proxy_named_fv == nullptr || proxy_named_fv == real_named_fv) {
        FreeLibrary(proxy);
        destroyContext(ctx);
        return 1;
    }
    auto wrapped_named_fv = reinterpret_cast<PfnClearNamedFramebufferfv>(proxy_named_fv);
    auto real_named_fv_fn = reinterpret_cast<PfnClearNamedFramebufferfv>(real_named_fv);

    const PROC proxy_get_string = proxy_get_proc("glGetString");
    check(proxy_get_string == reinterpret_cast<PROC>(api.getString), "glGetString forwarded unchanged");

    Target a;
    Target b;
    if (!createDepthTarget(api, 128, 96, a) || !createDepthTarget(api, 64, 64, b)) {
        std::printf("SKIP: DSA immutable depth targets could not be created\n");
        FreeLibrary(proxy);
        destroyContext(ctx);
        return kSkipReturnCode;
    }

    // 1. Named clear on an unbound DSA-created immutable depth target.
    drainErrors(api);
    api.bindFramebuffer(kGlReadFramebuffer, b.fbo);
    api.bindFramebuffer(kGlDrawFramebuffer, b.fbo);
    prefillDepth(api, a, b.fbo, 0.25f);
    std::vector<float> values;
    check(readDepth(api, a, values) && allValue(values, 0.25f), "prefill leaves depth at 0.25");
    float one = 1.0f;
    wrapped_named_fv(a.fbo, kGlDepth, 0, &one);
    api.finish();
    const GLenum clear_error = api.getError();
    check(clear_error == kGlNoError, "wrapped named depth clear leaves no GL error");
    check(readDepth(api, a, values) && allValue(values, 1.0f),
          "wrapped named depth clear writes 1.0 to unbound DSA target");
    GLint draw_after = -1;
    GLint read_after = -1;
    api.getIntegerv(kGlDrawFramebufferBinding, &draw_after);
    api.getIntegerv(kGlReadFramebufferBinding, &read_after);
    check(static_cast<GLuint>(draw_after) == b.fbo, "draw framebuffer binding restored");
    check(static_cast<GLuint>(read_after) == b.fbo, "read framebuffer binding unchanged");

    // 2. Scissor must be honored by the wrapped clear.
    prefillDepth(api, a, b.fbo, 0.25f);
    api.enable(kScissorTest);
    api.scissor(16, 12, 40, 30);
    wrapped_named_fv(a.fbo, kGlDepth, 0, &one);
    api.disable(kScissorTest);
    api.finish();
    check(api.getError() == kGlNoError, "scissored wrapped clear leaves no GL error");
    check(readDepth(api, a, values), "scissored clear readback succeeded");
    const size_t inside = countValue(values, 1.0f);
    const size_t outside = countValue(values, 0.25f);
    check(inside == 40u * 30u && inside + outside == values.size(),
          "scissor rectangle limits wrapped clear");
    api.getIntegerv(kGlDrawFramebufferBinding, &draw_after);
    check(static_cast<GLuint>(draw_after) == b.fbo, "draw binding stays B across scissored clear");

    // 3. Depth write mask must be honored.
    prefillDepth(api, a, b.fbo, 0.25f);
    api.depthMask(static_cast<GLboolean>(0));
    wrapped_named_fv(a.fbo, kGlDepth, 0, &one);
    api.depthMask(static_cast<GLboolean>(1));
    api.finish();
    check(api.getError() == kGlNoError, "masked wrapped clear leaves no GL error");
    check(readDepth(api, a, values) && allValue(values, 0.25f),
          "depth mask GL_FALSE suppresses wrapped clear");

    // 4. A pre-existing application GL error must not be consumed.
    prefillDepth(api, a, b.fbo, 0.25f);
    drainErrors(api);
    api.enable(static_cast<GLenum>(0xDEAD));
    wrapped_named_fv(a.fbo, kGlDepth, 0, &one);
    api.finish();
    const GLenum preserved_error = api.getError();
    check(preserved_error == kInvalidEnum, "pre-existing GL_INVALID_ENUM preserved across wrapped clear");
    drainErrors(api);

    // 5. Named clear while the target is already bound keeps working.
    api.bindFramebuffer(kGlDrawFramebuffer, a.fbo);
    float prep = 0.25f;
    api.clearBufferfv(kGlDepth, 0, &prep);
    api.finish();
    wrapped_named_fv(a.fbo, kGlDepth, 0, &one);
    api.finish();
    check(api.getError() == kGlNoError, "bound-target wrapped call leaves no GL error");
    check(readDepth(api, a, values) && allValue(values, 1.0f), "bound-target call clears correctly");
    api.getIntegerv(kGlDrawFramebufferBinding, &draw_after);
    check(static_cast<GLuint>(draw_after) == a.fbo, "bound target binding remains unchanged");

    // 6. Non-depth buffer through the wrapped fv entry point passes through.
    api.bindFramebuffer(kGlDrawFramebuffer, b.fbo);
    drainErrors(api);
    const GLfloat color_clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    wrapped_named_fv(a.fbo, kGlColor, 0, color_clear);
    drainErrors(api);  // depth-only FBO: the genuine driver's error behavior is passed through.
    api.bindFramebuffer(kGlDrawFramebuffer, 0);
    api.bindFramebuffer(kGlReadFramebuffer, 0);

    // 7. Ensure the unwrapped driver pointer still works for control comparison.
    prefillDepth(api, b, 0, 0.25f);
    real_named_fv_fn(b.fbo, kGlDepth, 0, &one);
    api.finish();
    check(api.getError() == kGlNoError, "unwrapped control named clear leaves no GL error");

    destroyTarget(api, a);
    destroyTarget(api, b);
    drainErrors(api);

    auto flush_stats = reinterpret_cast<BOOL(WINAPI*)()>(GetProcAddress(proxy, "ArcGL_FlushStats"));
    if (flush_stats) flush_stats();

    FreeLibrary(proxy);
    destroyContext(ctx);
    if (g_failures != 0) {
        std::fprintf(stderr, "arcgl_proxy_selftest: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("arcgl_proxy_selftest: PASS\n");
    return 0;
}
