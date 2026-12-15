// ArcGL independent diagnostic reproduction for named framebuffer clears.
// Builds with MSVC or MinGW-w64 C++20. No third-party code is vendored.

#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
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
#ifndef GL_DEPTH
#define GL_DEPTH 0x1801
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_TEXTURE_2D
#define GL_TEXTURE_2D 0x0DE1
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_DEPTH_TEST
#define GL_DEPTH_TEST 0x0B71
#endif
#ifndef GL_SCISSOR_TEST
#define GL_SCISSOR_TEST 0x0C11
#endif
#ifndef GL_DEPTH_WRITEMASK
#define GL_DEPTH_WRITEMASK 0x0B72
#endif
#ifndef GL_NO_ERROR
#define GL_NO_ERROR 0
#endif
#ifndef GL_FLOAT
#define GL_FLOAT 0x1406
#endif
#ifndef GL_UNSIGNED_BYTE
#define GL_UNSIGNED_BYTE 0x1401
#endif
#ifndef GL_VERSION
#define GL_VERSION 0x1F02
#endif
#ifndef GL_VENDOR
#define GL_VENDOR 0x1F00
#endif
#ifndef GL_RENDERER
#define GL_RENDERER 0x1F01
#endif
#ifndef GL_EXTENSIONS
#define GL_EXTENSIONS 0x1F03
#endif

#ifndef GL_NEAREST
#define GL_NEAREST 0x2600
#endif
#ifndef GL_TEXTURE_MIN_FILTER
#define GL_TEXTURE_MIN_FILTER 0x2801
#endif
#ifndef GL_TEXTURE_MAG_FILTER
#define GL_TEXTURE_MAG_FILTER 0x2800
#endif
#ifndef GL_DEPTH_COMPONENT
#define GL_DEPTH_COMPONENT 0x1902
#endif

static std::string glString(GLenum name) {
    const GLubyte* value = glGetString(name);
    return value ? reinterpret_cast<const char*>(value) : "<null>";
}

struct Api {
    GLenum (APIENTRY* GetError)() = nullptr;
    void (APIENTRY* GetIntegerv)(GLenum, GLint*) = nullptr;
    const GLubyte* (APIENTRY* GetString)(GLenum) = nullptr;
    void (APIENTRY* GenTextures)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindTexture)(GLenum, GLuint) = nullptr;
    void (APIENTRY* TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
    void (APIENTRY* TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    void (APIENTRY* GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindFramebuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY* FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum (APIENTRY* CheckFramebufferStatus)(GLenum) = nullptr;
    void (APIENTRY* DrawBuffers)(GLsizei, const GLenum*) = nullptr;
    void (APIENTRY* Clear)(GLbitfield) = nullptr;
    void (APIENTRY* ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (APIENTRY* ClearDepth)(GLdouble) = nullptr;
    void (APIENTRY* DepthMask)(GLboolean) = nullptr;
    void (APIENTRY* ClearBufferfv)(GLenum, GLint, const GLfloat*) = nullptr;
    void (APIENTRY* Finish)() = nullptr;
    void (APIENTRY* GetTexImage)(GLenum, GLint, GLenum, GLenum, void*) = nullptr;
    void (APIENTRY* CreateFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteFramebuffersDsa)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* NamedFramebufferTexture)(GLuint, GLenum, GLuint, GLint) = nullptr;
    GLenum (APIENTRY* CheckNamedFramebufferStatus)(GLuint, GLenum) = nullptr;
    void (APIENTRY* ClearNamedFramebufferfv)(GLuint, GLenum, GLint, const GLfloat*) = nullptr;
    void (APIENTRY* ClearNamedFramebufferiv)(GLuint, GLenum, GLint, const GLint*) = nullptr;
    void (APIENTRY* GetTextureImage)(GLuint, GLint, GLenum, GLenum, GLsizei, void*) = nullptr;
    void (APIENTRY* CreateTextures)(GLenum, GLsizei, GLuint*) = nullptr;
    void (APIENTRY* TextureStorage2D)(GLuint, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* TextureParameteri)(GLuint, GLenum, GLint) = nullptr;
    void (APIENTRY* NamedFramebufferDrawBuffers)(GLuint, GLsizei, const GLenum*) = nullptr;
};

template <typename T>
static T loadProc(const char* name) {
    PROC proc = wglGetProcAddress(name);
    if (reinterpret_cast<void*>(proc) == reinterpret_cast<void*>(1) ||
        reinterpret_cast<void*>(proc) == reinterpret_cast<void*>(2) ||
        reinterpret_cast<void*>(proc) == reinterpret_cast<void*>(3) ||
        reinterpret_cast<void*>(proc) == reinterpret_cast<void*>(-1)) {
        proc = nullptr;
    }
    return reinterpret_cast<T>(proc);
}

template <typename T>
static T loadAny(HMODULE glModule, const char* name) {
    FARPROC proc = wglGetProcAddress(name);
    const auto value = reinterpret_cast<intptr_t>(proc);
    if (proc != nullptr && value != 1 && value != 2 && value != 3 && value != -1) {
        return reinterpret_cast<T>(proc);
    }
    return reinterpret_cast<T>(GetProcAddress(glModule, name));
}

static bool loadApi(Api& api, HMODULE glModule) {
#define ARCGL_LOAD(field, procName) api.field = loadAny<decltype(api.field)>(glModule, procName)
    ARCGL_LOAD(GetError, "glGetError");
    ARCGL_LOAD(GetIntegerv, "glGetIntegerv");
    ARCGL_LOAD(GetString, "glGetString");
    ARCGL_LOAD(GenTextures, "glGenTextures");
    ARCGL_LOAD(DeleteTextures, "glDeleteTextures");
    ARCGL_LOAD(BindTexture, "glBindTexture");
    ARCGL_LOAD(TexImage2D, "glTexImage2D");
    ARCGL_LOAD(TexParameteri, "glTexParameteri");
    ARCGL_LOAD(GenFramebuffers, "glGenFramebuffers");
    ARCGL_LOAD(DeleteFramebuffers, "glDeleteFramebuffers");
    ARCGL_LOAD(BindFramebuffer, "glBindFramebuffer");
    ARCGL_LOAD(FramebufferTexture2D, "glFramebufferTexture2D");
    ARCGL_LOAD(CheckFramebufferStatus, "glCheckFramebufferStatus");
    ARCGL_LOAD(DrawBuffers, "glDrawBuffers");
    ARCGL_LOAD(Clear, "glClear");
    ARCGL_LOAD(ClearColor, "glClearColor");
    ARCGL_LOAD(ClearDepth, "glClearDepth");
    ARCGL_LOAD(DepthMask, "glDepthMask");
    ARCGL_LOAD(ClearBufferfv, "glClearBufferfv");
    ARCGL_LOAD(Finish, "glFinish");
    ARCGL_LOAD(GetTexImage, "glGetTexImage");
    ARCGL_LOAD(CreateFramebuffers, "glCreateFramebuffers");
    ARCGL_LOAD(DeleteFramebuffersDsa, "glDeleteFramebuffers");
    ARCGL_LOAD(NamedFramebufferTexture, "glNamedFramebufferTexture");
    ARCGL_LOAD(CheckNamedFramebufferStatus, "glCheckNamedFramebufferStatus");
    ARCGL_LOAD(ClearNamedFramebufferfv, "glClearNamedFramebufferfv");
    ARCGL_LOAD(ClearNamedFramebufferiv, "glClearNamedFramebufferiv");
    ARCGL_LOAD(GetTextureImage, "glGetTextureImage");
    ARCGL_LOAD(CreateTextures, "glCreateTextures");
    ARCGL_LOAD(TextureStorage2D, "glTextureStorage2D");
    ARCGL_LOAD(TextureParameteri, "glTextureParameteri");
    ARCGL_LOAD(NamedFramebufferDrawBuffers, "glNamedFramebufferDrawBuffers");
#undef ARCGL_LOAD
    return api.CreateFramebuffers && api.ClearNamedFramebufferfv && api.GetTexImage && api.BindFramebuffer;
}

struct Stats {
    size_t zeros = 0;
    size_t ones = 0;
    size_t middle = 0;
    size_t other = 0;
    float minValue = 0.0f;
    float maxValue = 0.0f;
};

static Stats classify(const std::vector<float>& values) {
    Stats s;
    s.minValue = 1000.0f;
    s.maxValue = -1000.0f;
    for (float v : values) {
        if (v == 0.0f) {
            ++s.zeros;
        } else if (v == 1.0f) {
            ++s.ones;
        } else if (v > 0.0f && v < 1.0f) {
            ++s.middle;
        } else {
            ++s.other;
        }
        s.minValue = std::min(s.minValue, v);
        s.maxValue = std::max(s.maxValue, v);
    }
    return s;
}

static Stats readDepthClassic(const Api& api, GLuint texture, int width, int height) {
    std::vector<float> pixels(static_cast<size_t>(width) * height, -42.0f);
    api.BindTexture(GL_TEXTURE_2D, texture);
    api.GetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, pixels.data());
    return classify(pixels);
}

static Stats readDepthDsa(const Api& api, GLuint texture, int width, int height) {
    std::vector<float> pixels(static_cast<size_t>(width) * height, -42.0f);
    if (api.GetTextureImage) {
        api.GetTextureImage(texture, 0, GL_DEPTH_COMPONENT, GL_FLOAT,
                            static_cast<GLsizei>(pixels.size() * sizeof(float)), pixels.data());
        return classify(pixels);
    }
    return readDepthClassic(api, texture, width, height);
}

struct Context {
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    HMODULE glModule = nullptr;
};

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static bool createContext(Context& ctx, int requestedMajor, int requestedMinor, int& outMajor, int& outMinor) {
    WNDCLASSW wc{};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ArcGLProbeWindow";
    RegisterClassW(&wc);

    ctx.window = CreateWindowExW(0, wc.lpszClassName, L"ArcGL probe", WS_OVERLAPPEDWINDOW,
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
    const int major = requestedMajor;
    const int minor = requestedMinor;
    if (createAttribs && requestedMajor > 0) {
        const int attribs[] = {
            0x2091, major,        // WGL_CONTEXT_MAJOR_VERSION_ARB
            0x2092, minor,        // WGL_CONTEXT_MINOR_VERSION_ARB
            0x9126, 0x00000001,   // WGL_CONTEXT_PROFILE_MASK_ARB, CORE_PROFILE_BIT
            0
        };
        HGLRC core = createAttribs(ctx.dc, nullptr, attribs);
        if (core) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(ctx.rc);
            ctx.rc = core;
            wglMakeCurrent(ctx.dc, core);
        }
    }
    outMajor = major;
    outMinor = minor;
    return true;
}

static void destroyContext(Context& ctx) {
    if (ctx.rc) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(ctx.rc);
    }
    if (ctx.dc) ReleaseDC(ctx.window, ctx.dc);
    if (ctx.window) DestroyWindow(ctx.window);
    if (ctx.glModule) FreeLibrary(ctx.glModule);
}

static std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        if (static_cast<unsigned char>(c) < 0x20) {
            out += ' ';
        } else {
            out.push_back(c);
        }
    }
    return out;
}

int main(int argc, char** argv) {
    Context ctx;
    int major = 3;
    int minor = 3;
    bool requestDsa = true;
    if (argc >= 3) {
        major = std::atoi(argv[1]);
        minor = std::atoi(argv[2]);
    }
    if (argc >= 4) {
        requestDsa = std::atoi(argv[3]) != 0;
    }
    const int requestedMajor = major;
    const int requestedMinor = minor;
    if (!createContext(ctx, requestedMajor, requestedMinor, major, minor)) {
        return 1;
    }
    Api api;
    if (!loadApi(api, ctx.glModule)) {
        std::fprintf(stderr, "Required GL entry points missing\n");
        destroyContext(ctx);
        return 2;
    }

    const std::string vendor = glString(GL_VENDOR);
    const std::string renderer = glString(GL_RENDERER);
    const std::string version = glString(GL_VERSION);

    GLint initialDrawFbo = 0;
    GLint initialReadFbo = 0;
    api.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &initialDrawFbo);
    api.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &initialReadFbo);

    std::printf("{\n");
    std::printf("  \"tool\": \"arcgl-probe-dsa-clear\",\n");
    std::printf("  \"vendor\": \"%s\",\n", jsonEscape(vendor).c_str());
    std::printf("  \"renderer\": \"%s\",\n", jsonEscape(renderer).c_str());
    std::printf("  \"version\": \"%s\",\n", jsonEscape(version).c_str());
    std::printf("  \"requested\": {\"major\": %d, \"minor\": %d, \"dsaImmutableObjects\": %s},\n",
                requestedMajor, requestedMinor, requestDsa ? "true" : "false");
    std::printf("  \"initialDrawFbo\": %d,\n", initialDrawFbo);
    std::printf("  \"initialReadFbo\": %d,\n", initialReadFbo);

    const int widths[] = {64, 1920};
    const int heights[] = {64, 991};
    bool first = true;
    std::printf("  \"depthCases\": [\n");
    for (int c = 0; c < 2; ++c) {
        const int width = widths[c];
        const int height = heights[c];
        GLuint tex = 0;
        GLuint fbo = 0;
        GLenum status = 0;
        const bool dsaObjects = requestDsa && api.CreateTextures && api.TextureStorage2D &&
                                api.CreateFramebuffers && api.NamedFramebufferTexture &&
                                api.CheckNamedFramebufferStatus;
        if (dsaObjects) {
            api.CreateTextures(GL_TEXTURE_2D, 1, &tex);
            api.TextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            api.TextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            api.TextureStorage2D(tex, 1, GL_DEPTH_COMPONENT24, width, height);
            api.CreateFramebuffers(1, &fbo);
            api.NamedFramebufferTexture(fbo, GL_DEPTH_ATTACHMENT, tex, 0);
            if (api.NamedFramebufferDrawBuffers) {
                api.NamedFramebufferDrawBuffers(fbo, 0, nullptr);
            }
            status = api.CheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER);
        } else {
            api.GenTextures(1, &tex);
            api.BindTexture(GL_TEXTURE_2D, tex);
            api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            api.TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0,
                           GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
            api.GenFramebuffers(1, &fbo);
            api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
            api.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, tex, 0);
            api.DrawBuffers(0, nullptr);
            status = api.CheckFramebufferStatus(GL_FRAMEBUFFER);
        }
        while (api.GetError() != GL_NO_ERROR) {}

        // Prepare a known intermediate value using the non-DSA path.
        float prep = 0.25f;
        GLint prevDraw = 0;
        api.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        api.ClearBufferfv(GL_DEPTH, 0, &prep);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, prevDraw);
        api.Finish();
        Stats prepStats = readDepthClassic(api, tex, width, height);
        const GLenum prepErr = api.GetError();

        // Non-DSA control: bind + glClearBufferfv.
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        float ones = 1.0f;
        api.ClearBufferfv(GL_DEPTH, 0, &ones);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, prevDraw);
        api.Finish();
        Stats controlStats = readDepthDsa(api, tex, width, height);
        const GLenum controlErr = api.GetError();

        // Re-prepare with 0.25, then test named DSA clear from a different binding.
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        api.ClearBufferfv(GL_DEPTH, 0, &prep);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, prevDraw);
        api.Finish();
        Stats namedPrepStats = readDepthDsa(api, tex, width, height);

        api.ClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &ones);
        const GLenum namedErr = api.GetError();
        api.Finish();
        Stats namedStats = readDepthDsa(api, tex, width, height);

        // Named DSA clear while the tested FBO is bound.
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        api.ClearBufferfv(GL_DEPTH, 0, &prep);
        api.Finish();
        api.ClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &ones);
        const GLenum namedBoundErr = api.GetError();
        api.Finish();
        Stats namedBoundStats = readDepthDsa(api, tex, width, height);
        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, prevDraw);

        if (!first) std::printf(",\n");
        first = false;
        std::printf("    {\"width\": %d, \"height\": %d, \"framebufferStatus\": %u, \"fbo\": %u, \"texture\": %u,\n", width, height, status, fbo, tex);
        std::printf("     \"prep\": {\"zero\": %zu, \"one\": %zu, \"middle\": %zu, \"min\": %.6f, \"max\": %.6f},\n",
                    prepStats.zeros, prepStats.ones, prepStats.middle, prepStats.minValue, prepStats.maxValue);
        std::printf("     \"controlBindClear\": {\"error\": %u, \"zero\": %zu, \"one\": %zu, \"middle\": %zu, \"min\": %.6f, \"max\": %.6f},\n",
                    controlErr, controlStats.zeros, controlStats.ones, controlStats.middle, controlStats.minValue, controlStats.maxValue);
        std::printf("     \"namedClear\": {\"error\": %u, \"zero\": %zu, \"one\": %zu, \"middle\": %zu, \"min\": %.6f, \"max\": %.6f},\n",
                    namedErr, namedStats.zeros, namedStats.ones, namedStats.middle, namedStats.minValue, namedStats.maxValue);
        std::printf("     \"namedClearWhileBound\": {\"error\": %u, \"zero\": %zu, \"one\": %zu, \"middle\": %zu, \"min\": %.6f, \"max\": %.6f},\n",
                    namedBoundErr, namedBoundStats.zeros, namedBoundStats.ones, namedBoundStats.middle, namedBoundStats.minValue, namedBoundStats.maxValue);
        std::printf("     \"namedPrepBefore\": {\"zero\": %zu, \"one\": %zu, \"middle\": %zu}, \"prepError\": %u, \"namedPrepZero\": %zu}",
                    namedPrepStats.zeros, namedPrepStats.ones, namedPrepStats.middle, prepErr,
                    namedPrepStats.zeros);

        api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw));
        api.BindTexture(GL_TEXTURE_2D, 0);
        api.DeleteFramebuffers(1, &fbo);
        api.DeleteTextures(1, &tex);
    }
    std::printf("\n  ]\n}\n");

    // Restore and clean up.
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(initialDrawFbo));
    destroyContext(ctx);
    return 0;
}
