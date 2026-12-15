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
    GLboolean (APIENTRY* isTexture)(GLuint) = nullptr;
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

struct ProxyApi {
    HMODULE module = nullptr;
    PROC (WINAPI* get_proc)(LPCSTR) = nullptr;
    PROC (WINAPI* get_default_proc)(LPCSTR) = nullptr;
    HGLRC (WINAPI* create_context)(HDC) = nullptr;
    BOOL (WINAPI* delete_context)(HGLRC) = nullptr;
    BOOL (WINAPI* make_current)(HDC, HGLRC) = nullptr;
    BOOL (WINAPI* flush_stats)() = nullptr;
};

struct WindowDc {
    HWND window = nullptr;
    HDC dc = nullptr;
};

const int kCore33Attribs[] = {
    0x2091, 3,        // WGL_CONTEXT_MAJOR_VERSION_ARB
    0x2092, 3,        // WGL_CONTEXT_MINOR_VERSION_ARB
    0x9126, 0x00001,  // WGL_CONTEXT_PROFILE_MASK_ARB, CORE_PROFILE_BIT
    0
};

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

bool prepareWindow(HWND& window, HDC& dc, std::string& skip_reason) {
    WNDCLASSW wc{};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ArcGLProxySelfTestWindow";
    RegisterClassW(&wc);
    window = CreateWindowExW(0, wc.lpszClassName, L"ArcGL proxy self-test", WS_POPUP, 0, 0,
                             96, 96, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) {
        skip_reason = "CreateWindowExW failed";
        return false;
    }
    dc = GetDC(window);
    if (!dc) {
        skip_reason = "GetDC failed";
        return false;
    }
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    const int format = ChoosePixelFormat(dc, &pfd);
    if (format == 0 || !SetPixelFormat(dc, format, &pfd)) {
        skip_reason = "SetPixelFormat failed";
        return false;
    }
    return true;
}

void destroyWindowDc(HWND& window, HDC& dc) {
    if (dc && window) {
        ReleaseDC(window, dc);
        dc = nullptr;
    }
    if (window) {
        DestroyWindow(window);
        window = nullptr;
    }
}

bool prepareWindowDc(WindowDc& target, std::string& reason) {
    return prepareWindow(target.window, target.dc, reason);
}

void destroyWindowDc(WindowDc& target) {
    destroyWindowDc(target.window, target.dc);
}

bool loadProxyApi(const std::wstring& path, ProxyApi& api, std::string& error) {
    api.module = LoadLibraryW(path.c_str());
    if (!api.module) {
        error = "LoadLibraryW proxy failed, error=" + std::to_string(GetLastError());
        return false;
    }
    api.get_proc = reinterpret_cast<PROC(WINAPI*)(LPCSTR)>(GetProcAddress(api.module, "wglGetProcAddress"));
    api.get_default_proc =
        reinterpret_cast<PROC(WINAPI*)(LPCSTR)>(GetProcAddress(api.module, "wglGetDefaultProcAddress"));
    api.create_context = reinterpret_cast<HGLRC(WINAPI*)(HDC)>(GetProcAddress(api.module, "wglCreateContext"));
    api.delete_context = reinterpret_cast<BOOL(WINAPI*)(HGLRC)>(GetProcAddress(api.module, "wglDeleteContext"));
    api.make_current = reinterpret_cast<BOOL(WINAPI*)(HDC, HGLRC)>(GetProcAddress(api.module, "wglMakeCurrent"));
    api.flush_stats = reinterpret_cast<BOOL(WINAPI*)()>(GetProcAddress(api.module, "ArcGL_FlushStats"));
    if (!api.get_proc || !api.get_default_proc || !api.create_context || !api.delete_context ||
        !api.make_current) {
        error = "proxy WGL exports missing";
        return false;
    }
    return true;
}

bool createModernContextViaProxy(const ProxyApi& proxy, HDC dc, HGLRC share, HGLRC& out) {
    PROC p = proxy.get_proc("wglCreateContextAttribsARB");
    if (!p) return false;
    auto create_attribs = reinterpret_cast<HGLRC(WINAPI*)(HDC, HGLRC, const int*)>(p);
    out = create_attribs(dc, share, kCore33Attribs);
    return out != nullptr;
}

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
    if (!prepareWindow(ctx.window, ctx.dc, skip_reason)) return false;
    ctx.system_opengl = GetModuleHandleW(L"opengl32.dll");
    if (!ctx.system_opengl) {
        skip_reason = "genuine system32 opengl32.dll module missing";
        return false;
    }
    ctx.system_get_proc = reinterpret_cast<PROC(WINAPI*)(LPCSTR)>(
        GetProcAddress(ctx.system_opengl, "wglGetProcAddress"));
    if (!ctx.system_get_proc) {
        skip_reason = "system wglGetProcAddress missing";
        return false;
    }
    HGLRC legacy = wglCreateContext(ctx.dc);
    if (!legacy || !wglMakeCurrent(ctx.dc, legacy)) {
        skip_reason = "wglCreateContext failed";
        return false;
    }
    auto create_attribs = reinterpret_cast<HGLRC(WINAPI*)(HDC, HGLRC, const int*)>(
        ctx.system_get_proc("wglCreateContextAttribsARB"));
    if (!create_attribs) {
        skip_reason = "wglCreateContextAttribsARB unavailable (no hardware GL 3.3)";
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(legacy);
        return false;
    }
    HGLRC core = create_attribs(ctx.dc, nullptr, kCore33Attribs);
    if (!core) {
        skip_reason = "GL 3.3 core context creation failed";
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(legacy);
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
    destroyWindowDc(ctx.window, ctx.dc);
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
    api.isTexture = loadProc<decltype(api.isTexture)>(ctx, "glIsTexture");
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
    return api.getString && api.getIntegerv && api.isFramebuffer && api.isTexture && api.bindFramebuffer &&
           api.clearBufferfv && api.createTextures && api.textureStorage2D && api.textureParameteri &&
           api.createFramebuffers && api.deleteFramebuffers && api.deleteTextures &&
           api.namedFramebufferTexture && api.checkNamedFramebufferStatus && api.bindTexture &&
           api.finish && api.getError && api.depthMask && api.enable && api.disable && api.scissor &&
           (api.getTextureImage || api.getTexImage);
}

// Reloads the DSA function set for the currently active context (real system
// wglGetProcAddress uses the calling thread's current context) and verifies a
// wrapped named depth clear works and restores the draw binding.
bool basicWrappedClearWorks(const Context& ctx, PROC wrapped_proc, int width, int height) {
    if (wrapped_proc == nullptr) return false;
    Api local;
    if (!loadApi(ctx, local)) return false;
    Target target;
    if (!createDepthTarget(local, width, height, target)) return false;
    local.bindFramebuffer(kGlDrawFramebuffer, target.fbo);
    float prep = 0.25f;
    local.clearBufferfv(kGlDepth, 0, &prep);
    local.bindFramebuffer(kGlDrawFramebuffer, 0);
    drainErrors(local);
    float one = 1.0f;
    reinterpret_cast<PfnClearNamedFramebufferfv>(wrapped_proc)(target.fbo, kGlDepth, 0, &one);
    local.finish();
    bool ok = local.getError() == kGlNoError;
    GLint draw_binding = -1;
    local.getIntegerv(kGlDrawFramebufferBinding, &draw_binding);
    ok = ok && draw_binding == 0;
    destroyTarget(local, target);
    return ok;
}

struct WorkerJob {
    const Context* ctx = nullptr;
    const ProxyApi* proxy = nullptr;
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    bool ok = false;
};

DWORD WINAPI workerThreadMain(LPVOID parameter) {
    WorkerJob* job = static_cast<WorkerJob*>(parameter);
    bool ok = false;
    if (job->proxy->make_current(job->dc, job->rc) && wglGetCurrentContext() == job->rc) {
        PROC wrapped = job->proxy->get_proc("glClearNamedFramebufferfv");
        if (wrapped != nullptr) {
            ok = basicWrappedClearWorks(*job->ctx, wrapped, 32, 32);
        }
    }
    job->proxy->make_current(nullptr, nullptr);
    job->ok = ok;
    return 0;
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

    ProxyApi proxy;
    std::string proxy_error;
    if (!loadProxyApi(proxy_path, proxy, proxy_error)) {
        std::fprintf(stderr, "FAIL: %s (%s)\n", proxy_error.c_str(), wideToUtf8(proxy_path).c_str());
        destroyContext(ctx);
        return 1;
    }
    auto proxy_get_proc = proxy.get_proc;

    Api api;
    if (!loadApi(ctx, api)) {
        std::printf("SKIP: required GL 3.3+/DSA setup entry points missing\n");
        FreeLibrary(proxy.module);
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
        FreeLibrary(proxy.module);
        destroyContext(ctx);
        return kSkipReturnCode;
    }

    // Lookup without a current context must return null and must not poison a
    // later valid lookup once a context is current again.
    check(wglMakeCurrent(nullptr, nullptr) != FALSE, "release context before no-current lookup");
    PROC no_context_clear = proxy_get_proc("glClearNamedFramebufferfv");
    check(no_context_clear == nullptr, "no-current wglGetProcAddress lookup returns null");
    check(wglMakeCurrent(ctx.dc, ctx.rc) != FALSE, "restore context before valid lookup");
    check(wglGetCurrentContext() == ctx.rc, "current context is primary modern context");

    PROC real_named_fv = realProc(ctx, "glClearNamedFramebufferfv");
    PROC proxy_named_fv = proxy_get_proc("glClearNamedFramebufferfv");
    PROC real_create_fbos = realProc(ctx, "glCreateFramebuffers");
    PROC proxy_create_fbos = proxy_get_proc("glCreateFramebuffers");
    check(real_named_fv != nullptr, "real glClearNamedFramebufferfv resolved");
    check(proxy_named_fv != nullptr, "valid lookup after no-current returns pointer");
    check(proxy_create_fbos == real_create_fbos, "non-wrapped function resolves identically");

    if (safe_mode_test) {
        check(proxy_named_fv == real_named_fv, "safe mode returns genuine named-clear pointer");
        const char* lifecycle_names[] = {
            "wglCreateContext",
            "wglDeleteContext",
            "wglMakeCurrent",
            "wglCreateContextAttribsARB",
            "wglMakeContextCurrentARB",
            "wglMakeContextCurrentEXT",
        };
        for (const char* name : lifecycle_names) {
            const PROC genuine = realProc(ctx, name);
            if (genuine == nullptr) continue;
            const PROC looked_up = proxy_get_proc(name);
            check(looked_up == genuine, "safe mode returns genuine lifecycle/WGL pointer");
        }
        check(wglGetCurrentContext() == ctx.rc, "safe mode lookup never changes current context");
        const PROC default_clear = proxy.get_default_proc("glClearNamedFramebufferfv");
        check(default_clear == nullptr, "safe mode default proc does not expose wrapped clear");
        FreeLibrary(proxy.module);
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
        FreeLibrary(proxy.module);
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
        FreeLibrary(proxy.module);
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

    // ------------------------------------------------------------------
    // Context dispatch/lifecycle tests (P0-A)
    // ------------------------------------------------------------------
    PROC real_create_ctx = realProc(ctx, "wglCreateContext");
    PROC real_delete_ctx = realProc(ctx, "wglDeleteContext");
    PROC real_make_ctx = realProc(ctx, "wglMakeCurrent");
    PROC real_attribs = realProc(ctx, "wglCreateContextAttribsARB");
    PROC proxy_create_ctx = proxy_get_proc("wglCreateContext");
    PROC proxy_delete_ctx = proxy_get_proc("wglDeleteContext");
    PROC proxy_make_ctx = proxy_get_proc("wglMakeCurrent");
    PROC proxy_attribs = proxy_get_proc("wglCreateContextAttribsARB");
    check(real_create_ctx != nullptr && proxy_create_ctx != nullptr && proxy_create_ctx != real_create_ctx,
          "wglCreateContext wrapper selected instead of genuine export");
    check(real_delete_ctx != nullptr && proxy_delete_ctx != nullptr && proxy_delete_ctx != real_delete_ctx,
          "wglDeleteContext wrapper selected instead of genuine export");
    check(real_make_ctx != nullptr && proxy_make_ctx != nullptr && proxy_make_ctx != real_make_ctx,
          "wglMakeCurrent wrapper selected instead of genuine export");
    check(real_attribs != nullptr && proxy_attribs != nullptr && proxy_attribs != real_attribs,
          "wglCreateContextAttribsARB wrapper selected instead of genuine pointer");
    if (const PROC real_mca = realProc(ctx, "wglMakeContextCurrentARB")) {
        const PROC proxy_mca = proxy_get_proc("wglMakeContextCurrentARB");
        check(proxy_mca != nullptr && proxy_mca != real_mca,
              "wglMakeContextCurrentARB wrapper selected when supported");
    } else {
        std::printf("SKIP: wglMakeContextCurrentARB not exposed by driver\n");
    }
    if (const PROC real_mce = realProc(ctx, "wglMakeContextCurrentEXT")) {
        const PROC proxy_mce = proxy_get_proc("wglMakeContextCurrentEXT");
        check(proxy_mce != nullptr && proxy_mce != real_mce,
              "wglMakeContextCurrentEXT wrapper selected when supported");
    }
    const PROC default_create = proxy.get_default_proc("wglCreateContext");
    check(default_create != nullptr && default_create != proxy_create_ctx,
          "default proc returns genuine legacy export, never wrapper");
    check(proxy.get_default_proc("glClearNamedFramebufferfv") == nullptr,
          "default proc never returns wrapped extension pointer");

    check(proxy.make_current(nullptr, nullptr) != FALSE, "proxy wglMakeCurrent release succeeds");
    check(proxy_get_proc("glClearNamedFramebufferfv") == nullptr,
          "no-current lookup after observed release stays null");
    if (proxy_make_ctx != nullptr) {
        auto resolved_make = reinterpret_cast<PfnWglMakeCurrent>(proxy_make_ctx);
        check(resolved_make(ctx.dc, ctx.rc) != FALSE,
              "resolved wglMakeCurrent wrapper works without current context");
        check(wglGetCurrentContext() == ctx.rc, "primary context current after wrapper restore");
    } else {
        check(proxy.make_current(ctx.dc, ctx.rc) != FALSE, "restore primary context");
    }

    WindowDc win2;
    std::string window_error;
    const bool win2_ok = prepareWindowDc(win2, window_error);
    check(win2_ok, "secondary test window created");

    if (win2_ok) {
        // Legacy context via the resolved wglCreateContext wrapper.
        HGLRC legacy = nullptr;
        if (proxy_create_ctx != nullptr) {
            legacy = reinterpret_cast<PfnWglCreateContext>(proxy_create_ctx)(win2.dc);
        }
        check(legacy != nullptr, "wrapped wglCreateContext creates legacy context");
        if (legacy != nullptr) {
            check(proxy.make_current(win2.dc, legacy) != FALSE, "switch to legacy context via proxy");
            check(wglGetCurrentContext() == legacy, "current context is legacy context");
            const PROC legacy_get_string = realProc(ctx, "glGetString");
            check(legacy_get_string != nullptr, "glGetString resolves in legacy context");
            if (legacy_get_string != nullptr) {
                const GLubyte* legacy_version = reinterpret_cast<PfnGetString>(legacy_get_string)(kGlVersion);
                check(legacy_version != nullptr && legacy_version[0] != '\0',
                      "legacy context reports GL version");
            }
            check(proxy_get_proc("glGetString") == legacy_get_string,
                  "legacy context non-wrapped lookup resolves genuine pointer");
            check(wglGetCurrentContext() == legacy, "lookup did not change legacy current context");
            check(proxy.make_current(ctx.dc, ctx.rc) != FALSE, "restore primary context from legacy");
            check(wglGetCurrentContext() == ctx.rc, "primary current after legacy switch");
            check(proxy_delete_ctx != nullptr &&
                      reinterpret_cast<PfnWglDeleteContext>(proxy_delete_ctx)(legacy) != FALSE,
                  "wrapped wglDeleteContext deletes legacy context");
        }

        // Second non-shared modern context: switching and share-group isolation.
        HGLRC modern2 = nullptr;
        const bool created_modern2 = createModernContextViaProxy(proxy, win2.dc, nullptr, modern2);
        check(created_modern2 && modern2 != nullptr,
              "wrapped wglCreateContextAttribsARB creates second modern context");
        if (modern2 != nullptr) {
            Target primary_target;
            const bool primary_target_ok = createDepthTarget(api, 64, 64, primary_target);
            check(primary_target_ok, "primary context depth target created");
            GLuint primary_texture = 0;
            api.createTextures(kTexture2D, 1, &primary_texture);
            api.finish();
            drainErrors(api);

            check(proxy.make_current(win2.dc, modern2) != FALSE, "switch to second modern context");
            check(wglGetCurrentContext() == modern2, "current context is second modern context");
            Api api2;
            const bool api2_ok = loadApi(ctx, api2);
            check(api2_ok, "DSA entry points load on second modern context");
            if (api2_ok) {
                if (primary_target_ok) {
                    check(api2.isFramebuffer(primary_target.fbo) == 0,
                          "non-shared context does not see primary context FBO");
                }
                if (primary_texture != 0) {
                    check(api2.isTexture(primary_texture) == 0,
                          "non-shared context does not see primary context texture");
                }
                Target second_target;
                {
                    const bool second_target_ok = createDepthTarget(api2, 32, 32, second_target);
                    check(second_target_ok, "depth target created on second context");
                    if (second_target_ok) {
                        drainErrors(api2);
                        float clear_value = 1.0f;
                        auto wrapped_second = reinterpret_cast<PfnClearNamedFramebufferfv>(
                            proxy_get_proc("glClearNamedFramebufferfv"));
                        if (wrapped_second != nullptr) {
                            wrapped_second(second_target.fbo, kGlDepth, 0, &clear_value);
                        }
                        api2.finish();
                        check(wrapped_second != nullptr &&
                                  wrapped_second == reinterpret_cast<PfnClearNamedFramebufferfv>(proxy_named_fv),
                              "wrapper pointer stable across contexts");
                        check(api2.getError() == kGlNoError, "wrapped clear leaves no error on second context");
                        GLint draw_binding = -1;
                        api2.getIntegerv(kGlDrawFramebufferBinding, &draw_binding);
                        check(draw_binding == 0, "draw binding restored on second context");
                        destroyTarget(api2, second_target);
                    }
                }
            }
            check(proxy.make_current(ctx.dc, ctx.rc) != FALSE, "switch back to primary context");
            check(wglGetCurrentContext() == ctx.rc, "primary context current after switch back");
            if (primary_texture != 0) api.deleteTextures(1, &primary_texture);
            if (primary_target_ok) destroyTarget(api, primary_target);
            drainErrors(api);

            check(proxy_delete_ctx != nullptr &&
                      reinterpret_cast<PfnWglDeleteContext>(proxy_delete_ctx)(modern2) != FALSE,
                  "second modern context deleted via proxy");
        }

        // Shared modern context (if the driver supports sharing).
        HGLRC shared_ctx = nullptr;
        if (createModernContextViaProxy(proxy, win2.dc, ctx.rc, shared_ctx)) {
            GLuint shared_texture = 0;
            api.createTextures(kTexture2D, 1, &shared_texture);
            api.finish();
            drainErrors(api);
            check(proxy.make_current(win2.dc, shared_ctx) != FALSE, "switch to shared modern context");
            Api shared_api;
            const bool shared_api_ok = loadApi(ctx, shared_api);
            check(shared_api_ok, "DSA entry points load on shared context");
            if (shared_api_ok) {
                check(shared_texture != 0 && shared_api.isTexture(shared_texture) != 0,
                      "shared context sees primary context texture");
                Target shared_target;
                if (createDepthTarget(shared_api, 32, 32, shared_target)) {
                    drainErrors(shared_api);
                    float clear_value = 1.0f;
                    auto wrapped_shared = reinterpret_cast<PfnClearNamedFramebufferfv>(
                        proxy_get_proc("glClearNamedFramebufferfv"));
                    if (wrapped_shared != nullptr) {
                        wrapped_shared(shared_target.fbo, kGlDepth, 0, &clear_value);
                    }
                    shared_api.finish();
                    check(wrapped_shared != nullptr && shared_api.getError() == kGlNoError,
                          "wrapped clear works on shared context");
                    destroyTarget(shared_api, shared_target);
                }
            }
            check(proxy.make_current(ctx.dc, ctx.rc) != FALSE, "restore primary after shared context");
            check(wglGetCurrentContext() == ctx.rc, "primary current after shared context");
            if (shared_texture != 0) api.deleteTextures(1, &shared_texture);
            drainErrors(api);
            check(proxy_delete_ctx != nullptr &&
                      reinterpret_cast<PfnWglDeleteContext>(proxy_delete_ctx)(shared_ctx) != FALSE,
                  "shared context deleted via proxy");
        } else {
            std::printf("SKIP: shared modern context creation unsupported by driver\n");
        }

        // Delete/recreate on the same DC with observed lifecycle transitions.
        HGLRC first = nullptr;
        const bool first_created = createModernContextViaProxy(proxy, win2.dc, nullptr, first);
        check(first_created && first != nullptr, "delete/recreate: first modern context created");
        if (first != nullptr) {
            check(proxy.make_current(win2.dc, first) != FALSE, "delete/recreate: first context current");
            check(basicWrappedClearWorks(ctx, proxy_get_proc("glClearNamedFramebufferfv"), 32, 32),
                  "delete/recreate: wrapped clear works on first context");
            check(proxy.make_current(ctx.dc, ctx.rc) != FALSE,
                  "delete/recreate: primary restored before delete");
            check(proxy_delete_ctx != nullptr &&
                      reinterpret_cast<PfnWglDeleteContext>(proxy_delete_ctx)(first) != FALSE,
                  "delete/recreate: first context deleted via proxy");
        }
        HGLRC second = nullptr;
        const bool second_created = createModernContextViaProxy(proxy, win2.dc, nullptr, second);
        check(second_created && second != nullptr, "delete/recreate: recreated context created");
        if (second != nullptr) {
            check(proxy.make_current(win2.dc, second) != FALSE, "delete/recreate: recreated context current");
            check(basicWrappedClearWorks(ctx, proxy_get_proc("glClearNamedFramebufferfv"), 32, 32),
                  "delete/recreate: wrapped clear works after handle delete/recreate");
            check(proxy.make_current(ctx.dc, ctx.rc) != FALSE, "delete/recreate: primary restored finally");
            check(proxy_delete_ctx != nullptr &&
                      reinterpret_cast<PfnWglDeleteContext>(proxy_delete_ctx)(second) != FALSE,
                  "delete/recreate: recreated context deleted via proxy");
        }
    }
    destroyWindowDc(win2);

    // Concurrent independent contexts, each current on its own worker thread.
    WindowDc worker_win1;
    WindowDc worker_win2;
    std::string worker_window_error;
    const bool worker_windows_ok = prepareWindowDc(worker_win1, worker_window_error) &&
                                   prepareWindowDc(worker_win2, worker_window_error);
    check(worker_windows_ok, "worker windows created");
    HGLRC worker_ctx1 = nullptr;
    HGLRC worker_ctx2 = nullptr;
    if (worker_windows_ok) {
        check(createModernContextViaProxy(proxy, worker_win1.dc, nullptr, worker_ctx1) &&
                  worker_ctx1 != nullptr,
              "worker context 1 created");
        check(createModernContextViaProxy(proxy, worker_win2.dc, nullptr, worker_ctx2) &&
                  worker_ctx2 != nullptr,
              "worker context 2 created");
    }
    if (worker_ctx1 != nullptr && worker_ctx2 != nullptr) {
        check(proxy.make_current(nullptr, nullptr) != FALSE, "release primary before worker threads");
        WorkerJob jobs[2];
        jobs[0].ctx = &ctx;
        jobs[0].proxy = &proxy;
        jobs[0].dc = worker_win1.dc;
        jobs[0].rc = worker_ctx1;
        jobs[1].ctx = &ctx;
        jobs[1].proxy = &proxy;
        jobs[1].dc = worker_win2.dc;
        jobs[1].rc = worker_ctx2;
        HANDLE threads[2]{};
        threads[0] = CreateThread(nullptr, 0, &workerThreadMain, &jobs[0], 0, nullptr);
        threads[1] = CreateThread(nullptr, 0, &workerThreadMain, &jobs[1], 0, nullptr);
        check(threads[0] != nullptr && threads[1] != nullptr, "worker threads started");
        if (threads[0] != nullptr) WaitForSingleObject(threads[0], 15000);
        if (threads[1] != nullptr) WaitForSingleObject(threads[1], 15000);
        if (threads[0] != nullptr) CloseHandle(threads[0]);
        if (threads[1] != nullptr) CloseHandle(threads[1]);
        check(jobs[0].ok, "independent context 1 renders through wrapper on worker thread");
        check(jobs[1].ok, "independent context 2 renders through wrapper on worker thread");
        check(proxy.make_current(ctx.dc, ctx.rc) != FALSE, "restore primary after worker threads");
        check(wglGetCurrentContext() == ctx.rc, "primary current after worker threads");
    }
    if (worker_ctx1 != nullptr && proxy_delete_ctx != nullptr) {
        check(reinterpret_cast<PfnWglDeleteContext>(proxy_delete_ctx)(worker_ctx1) != FALSE,
              "worker context 1 deleted via proxy");
    }
    if (worker_ctx2 != nullptr && proxy_delete_ctx != nullptr) {
        check(reinterpret_cast<PfnWglDeleteContext>(proxy_delete_ctx)(worker_ctx2) != FALSE,
              "worker context 2 deleted via proxy");
    }
    destroyWindowDc(worker_win1);
    destroyWindowDc(worker_win2);

    if (proxy.flush_stats != nullptr) proxy.flush_stats();

    FreeLibrary(proxy.module);
    destroyContext(ctx);
    if (g_failures != 0) {
        std::fprintf(stderr, "arcgl_proxy_selftest: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("arcgl_proxy_selftest: PASS\n");
    return 0;
}
