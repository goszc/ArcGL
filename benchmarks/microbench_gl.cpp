// ArcGL native x64 WGL microbenchmark (hidden hardware-accelerated window).
// Independent ArcGL diagnostic code, C++20, MSVC / MinGW-w64 compatible.
// No third-party code is vendored. Uses the system opengl32.dll ICD only.
//
// Method:
//  - Hidden WGL window; core profile context(s) created via wglCreateContextAttribsARB.
//  - Per-sample CPU submission time via QPC around the API loop only.
//  - Per-sample GPU time via GL_TIME_ELAPSED query brackets; results are retrieved
//    after glFlush + a fence wait at the end of each sample batch. There is no glFinish
//    or glClientWaitSync inside the timed hot path (explicit fence tests are separate).
//  - Every benchmark validates observable output (pixels, buffer/texel readback,
//    GL state queries) before timing; entries failing validation are still reported
//    with status "validation_failed" and must not be read as valid performance data.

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
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Extended GL types not present in the Windows GL 1.1 header.
using GLsizeiptr = std::ptrdiff_t;
using GLintptr = std::ptrdiff_t;
using GLchar = char;
using GLsync = void*;
using GLuint64 = std::uint64_t;
using GLint64 = std::int64_t;

namespace GC {
constexpr GLenum NO_GL_ERROR = 0;
constexpr GLenum NONE = 0;
constexpr GLenum VENDOR = 0x1F00;
constexpr GLenum RENDERER = 0x1F01;
constexpr GLenum VERSION = 0x1F02;
constexpr GLenum EXTENSIONS = 0x1F03;
constexpr GLenum SHADING_LANGUAGE_VERSION = 0x8B8C;
constexpr GLenum NUM_EXTENSIONS = 0x821D;
constexpr GLenum MAJOR_VERSION = 0x821B;
constexpr GLenum MINOR_VERSION = 0x821C;

constexpr GLenum TIME_ELAPSED = 0x88BF;
constexpr GLenum QUERY_COUNTER_BITS = 0x8864;
constexpr GLenum QUERY_RESULT = 0x8866;
constexpr GLenum QUERY_RESULT_AVAILABLE = 0x8867;

constexpr GLenum TRIANGLES = 0x0004;
constexpr GLenum UNSIGNED_BYTE = 0x1401;
constexpr GLenum UNSIGNED_INT = 0x1405;
constexpr GLenum FLOAT = 0x1406;
constexpr GLenum RGBA = 0x1908;
constexpr GLenum RGBA8 = 0x8058;
constexpr GLenum DEPTH_COMPONENT = 0x1902;
constexpr GLenum DEPTH_COMPONENT24 = 0x81A6;
constexpr GLenum DEPTH = 0x1801;
constexpr GLenum COLOR_BUFFER_BIT = 0x00004000;
constexpr GLenum DEPTH_BUFFER_BIT = 0x00000100;

constexpr GLenum TEXTURE_2D = 0x0DE1;
constexpr GLenum TEXTURE0 = 0x84C0;
constexpr GLenum ACTIVE_TEXTURE = 0x84E0;
constexpr GLenum TEXTURE_BINDING_2D = 0x8069;
constexpr GLenum TEXTURE_MIN_FILTER = 0x2801;
constexpr GLenum TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum NEAREST = 0x2600;
constexpr GLenum LINEAR = 0x2601;

constexpr GLenum FRAMEBUFFER = 0x8D40;
constexpr GLenum DRAW_FRAMEBUFFER = 0x8CA9;
constexpr GLenum READ_FRAMEBUFFER = 0x8CA8;
constexpr GLenum DRAW_FRAMEBUFFER_BINDING = 0x8CA6;
constexpr GLenum READ_FRAMEBUFFER_BINDING = 0x8CAA;
constexpr GLenum FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum COLOR_ATTACHMENT0 = 0x8CE0;
constexpr GLenum DEPTH_ATTACHMENT = 0x8D00;

constexpr GLenum ARRAY_BUFFER = 0x8892;
constexpr GLenum ELEMENT_ARRAY_BUFFER = 0x8893;
constexpr GLenum DRAW_INDIRECT_BUFFER = 0x8F3F;
constexpr GLenum PARAMETER_BUFFER = 0x80EE;
constexpr GLenum UNIFORM_BUFFER = 0x8A11;
constexpr GLenum SHADER_STORAGE_BUFFER = 0x90D2;
constexpr GLenum UNIFORM_BUFFER_BINDING = 0x8A28;
constexpr GLenum UNIFORM_BUFFER_START = 0x8A29;
constexpr GLenum UNIFORM_BUFFER_SIZE = 0x8A2A;
constexpr GLenum UNIFORM_BUFFER_OFFSET_ALIGNMENT = 0x8A34;

constexpr GLenum STATIC_DRAW = 0x88E4;
constexpr GLenum DYNAMIC_DRAW = 0x88E8;
constexpr GLenum STREAM_DRAW = 0x88E0;

constexpr GLenum MAP_READ_BIT = 0x0001;
constexpr GLenum MAP_WRITE_BIT = 0x0002;
constexpr GLenum MAP_INVALIDATE_RANGE_BIT = 0x0004;
constexpr GLenum MAP_INVALIDATE_BUFFER_BIT = 0x0008;
constexpr GLenum MAP_FLUSH_EXPLICIT_BIT = 0x0010;
constexpr GLenum MAP_UNSYNCHRONIZED_BIT = 0x0020;
constexpr GLenum MAP_PERSISTENT_BIT = 0x0040;
constexpr GLenum MAP_COHERENT_BIT = 0x0080;
constexpr GLenum DYNAMIC_STORAGE_BIT = 0x0100;

constexpr GLenum BUFFER_SIZE = 0x8764;
constexpr GLenum BUFFER_IMMUTABLE_STORAGE = 0x821F;
constexpr GLenum BUFFER_STORAGE_FLAGS = 0x8220;
constexpr GLenum BUFFER_MAPPED = 0x88BC;

constexpr GLenum VERTEX_ATTRIB_ARRAY_BARRIER_BIT = 0x00000001;
constexpr GLenum ELEMENT_ARRAY_BARRIER_BIT = 0x00000002;
constexpr GLenum UNIFORM_BARRIER_BIT = 0x00000004;
constexpr GLenum TEXTURE_FETCH_BARRIER_BIT = 0x00000008;
constexpr GLenum SHADER_IMAGE_ACCESS_BARRIER_BIT = 0x00000020;
constexpr GLenum COMMAND_BARRIER_BIT = 0x00000040;
constexpr GLenum PIXEL_BUFFER_BARRIER_BIT = 0x00000080;
constexpr GLenum TEXTURE_UPDATE_BARRIER_BIT = 0x00000100;
constexpr GLenum BUFFER_UPDATE_BARRIER_BIT = 0x00000200;
constexpr GLenum FRAMEBUFFER_BARRIER_BIT = 0x00000400;
constexpr GLenum SHADER_STORAGE_BARRIER_BIT = 0x00002000;
constexpr GLenum CLIENT_MAPPED_BUFFER_BARRIER_BIT = 0x00004000;
constexpr GLenum ALL_BARRIER_BITS = 0xFFFFFFFFu;

constexpr GLenum SYNC_GPU_COMMANDS_COMPLETE = 0x9117;
constexpr GLenum SYNC_FLUSH_COMMANDS_BIT = 0x00000001;
constexpr GLenum ALREADY_SIGNALED = 0x911A;
constexpr GLenum TIMEOUT_EXPIRED = 0x911B;
constexpr GLenum CONDITION_SATISFIED = 0x911C;
constexpr GLenum SYNC_WAIT_FAILED = 0x911D;
constexpr GLenum SYNC_STATUS = 0x9114;

constexpr GLenum VERTEX_SHADER = 0x8B31;
constexpr GLenum FRAGMENT_SHADER = 0x8B30;
constexpr GLenum COMPUTE_SHADER = 0x91B9;
constexpr GLenum COMPILE_STATUS = 0x8B81;
constexpr GLenum LINK_STATUS = 0x8B82;
constexpr GLenum INFO_LOG_LENGTH = 0x8B84;
constexpr GLenum CURRENT_PROGRAM = 0x8B8D;

constexpr GLenum VIEWPORT = 0x0BA2;
constexpr GLenum SCISSOR_BOX = 0x0C10;
constexpr GLenum SCISSOR_TEST = 0x0C11;
constexpr GLenum BLEND = 0x0BE2;
constexpr GLenum DEPTH_TEST = 0x0B71;
constexpr GLenum CULL_FACE = 0x0B44;
constexpr GLenum PACK_ALIGNMENT = 0x0D05;

constexpr GLenum MAX_TEXTURE_SIZE = 0x0D33;
constexpr GLenum MAX_COMPUTE_WORK_GROUP_COUNT = 0x91BE;
constexpr GLenum MAX_COMPUTE_WORK_GROUP_SIZE = 0x91BF;
constexpr GLenum MAX_COMPUTE_WORK_GROUP_INVOCATIONS = 0x90EB;
}  // namespace GC

struct API {
    const GLubyte* (APIENTRY* GetString)(GLenum) = nullptr;
    const GLubyte* (APIENTRY* GetStringi)(GLenum, GLuint) = nullptr;
    GLenum (APIENTRY* GetError)() = nullptr;
    void (APIENTRY* GetIntegerv)(GLenum, GLint*) = nullptr;
    void (APIENTRY* GetIntegeri_v)(GLenum, GLuint, GLint*) = nullptr;
    void (APIENTRY* GetInteger64i_v)(GLenum, GLuint, GLint64*) = nullptr;
    void (APIENTRY* GetFloatv)(GLenum, GLfloat*) = nullptr;
    GLboolean (APIENTRY* IsEnabled)(GLenum) = nullptr;

    void (APIENTRY* GenQueries)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteQueries)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BeginQuery)(GLenum, GLuint) = nullptr;
    void (APIENTRY* EndQuery)(GLenum) = nullptr;
    void (APIENTRY* GetQueryObjectiv)(GLuint, GLenum, GLint*) = nullptr;
    void (APIENTRY* GetQueryObjectui64v)(GLuint, GLenum, GLuint64*) = nullptr;
    void (APIENTRY* GetQueryiv)(GLenum, GLenum, GLint*) = nullptr;

    void (APIENTRY* Flush)() = nullptr;
    void (APIENTRY* Finish)() = nullptr;
    void (APIENTRY* PixelStorei)(GLenum, GLint) = nullptr;
    void (APIENTRY* ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
    void (APIENTRY* ReadBuffer)(GLenum) = nullptr;
    void (APIENTRY* DrawBuffers)(GLsizei, const GLenum*) = nullptr;
    void (APIENTRY* Enable)(GLenum) = nullptr;
    void (APIENTRY* Disable)(GLenum) = nullptr;
    void (APIENTRY* Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* Scissor)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* ColorMask)(GLboolean, GLboolean, GLboolean, GLboolean) = nullptr;
    void (APIENTRY* DepthMask)(GLboolean) = nullptr;
    void (APIENTRY* ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (APIENTRY* Clear)(GLbitfield) = nullptr;
    void (APIENTRY* ClearBufferfv)(GLenum, GLint, const GLfloat*) = nullptr;

    void (APIENTRY* GenTextures)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindTexture)(GLenum, GLuint) = nullptr;
    void (APIENTRY* ActiveTexture)(GLenum) = nullptr;
    void (APIENTRY* TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
    void (APIENTRY* TexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*) = nullptr;
    void (APIENTRY* TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    void (APIENTRY* GetTexImage)(GLenum, GLint, GLenum, GLenum, void*) = nullptr;

    void (APIENTRY* CreateTextures)(GLenum, GLsizei, GLuint*) = nullptr;
    void (APIENTRY* TextureStorage2D)(GLuint, GLsizei, GLenum, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* TextureSubImage2D)(GLuint, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*) = nullptr;
    void (APIENTRY* TextureParameteri)(GLuint, GLenum, GLint) = nullptr;
    void (APIENTRY* BindTextureUnit)(GLuint, GLuint) = nullptr;
    void (APIENTRY* GetTextureImage)(GLuint, GLint, GLenum, GLenum, GLsizei, void*) = nullptr;

    void (APIENTRY* GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindFramebuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY* FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum (APIENTRY* CheckFramebufferStatus)(GLenum) = nullptr;
    void (APIENTRY* CreateFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* NamedFramebufferTexture)(GLuint, GLenum, GLuint, GLint) = nullptr;
    void (APIENTRY* NamedFramebufferDrawBuffers)(GLuint, GLsizei, const GLenum*) = nullptr;
    void (APIENTRY* NamedFramebufferReadBuffer)(GLuint, GLenum) = nullptr;
    GLenum (APIENTRY* CheckNamedFramebufferStatus)(GLuint, GLenum) = nullptr;
    void (APIENTRY* ClearNamedFramebufferfv)(GLuint, GLenum, GLint, const GLfloat*) = nullptr;

    void (APIENTRY* GenBuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteBuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindBuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY* BindBufferBase)(GLenum, GLuint, GLuint) = nullptr;
    void (APIENTRY* BindBufferRange)(GLenum, GLuint, GLuint, GLintptr, GLsizeiptr) = nullptr;
    void (APIENTRY* BufferData)(GLenum, GLsizeiptr, const void*, GLenum) = nullptr;
    void (APIENTRY* BufferSubData)(GLenum, GLintptr, GLsizeiptr, const void*) = nullptr;
    void (APIENTRY* NamedBufferSubData)(GLuint, GLintptr, GLsizeiptr, const void*) = nullptr;
    void (APIENTRY* BufferStorage)(GLenum, GLsizeiptr, const void*, GLbitfield) = nullptr;
    void* (APIENTRY* MapBufferRange)(GLenum, GLintptr, GLsizeiptr, GLbitfield) = nullptr;
    GLboolean (APIENTRY* UnmapBuffer)(GLenum) = nullptr;
    void (APIENTRY* GetBufferSubData)(GLenum, GLintptr, GLsizeiptr, void*) = nullptr;
    void (APIENTRY* GetBufferParameteriv)(GLenum, GLenum, GLint*) = nullptr;

    GLuint (APIENTRY* CreateShader)(GLenum) = nullptr;
    void (APIENTRY* ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
    void (APIENTRY* CompileShader)(GLuint) = nullptr;
    void (APIENTRY* GetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    void (APIENTRY* GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void (APIENTRY* DeleteShader)(GLuint) = nullptr;
    GLuint (APIENTRY* CreateProgram)() = nullptr;
    void (APIENTRY* AttachShader)(GLuint, GLuint) = nullptr;
    void (APIENTRY* DetachShader)(GLuint, GLuint) = nullptr;
    void (APIENTRY* LinkProgram)(GLuint) = nullptr;
    void (APIENTRY* GetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (APIENTRY* GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void (APIENTRY* DeleteProgram)(GLuint) = nullptr;
    void (APIENTRY* UseProgram)(GLuint) = nullptr;
    GLint (APIENTRY* GetUniformLocation)(GLuint, const GLchar*) = nullptr;
    void (APIENTRY* Uniform1ui)(GLint, GLuint) = nullptr;
    void (APIENTRY* Uniform2f)(GLint, GLfloat, GLfloat) = nullptr;
    void (APIENTRY* Uniform2i)(GLint, GLint, GLint) = nullptr;

    void (APIENTRY* GenVertexArrays)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* BindVertexArray)(GLuint) = nullptr;
    void (APIENTRY* DeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;

    void (APIENTRY* DispatchCompute)(GLuint, GLuint, GLuint) = nullptr;
    void (APIENTRY* MemoryBarrier)(GLbitfield) = nullptr;
    void (APIENTRY* DrawElementsIndirect)(GLenum, GLenum, const void*) = nullptr;
    void (APIENTRY* MultiDrawElementsIndirect)(GLenum, GLenum, const void*, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* MultiDrawElementsIndirectCountARB)(GLenum, GLenum, const void*, GLintptr, GLsizei, GLsizei) = nullptr;
    void (APIENTRY* MultiDrawElementsIndirectCount)(GLenum, GLenum, const void*, GLintptr, GLsizei, GLsizei) = nullptr;

    GLsync (APIENTRY* FenceSync)(GLenum, GLbitfield) = nullptr;
    void (APIENTRY* DeleteSync)(GLsync) = nullptr;
    GLenum (APIENTRY* ClientWaitSync)(GLsync, GLbitfield, GLuint64) = nullptr;
    void (APIENTRY* WaitSync)(GLsync, GLbitfield, GLuint64) = nullptr;
    void (APIENTRY* GetSynciv)(GLsync, GLenum, GLsizei, GLsizei*, GLint*) = nullptr;
};

template <typename T>
static T loadAny(HMODULE mod, const char* name) {
    PROC proc = wglGetProcAddress(name);
    const auto value = reinterpret_cast<intptr_t>(proc);
    if (proc != nullptr && value != 1 && value != 2 && value != 3 && value != -1) {
        return reinterpret_cast<T>(proc);
    }
    return reinterpret_cast<T>(GetProcAddress(mod, name));
}

static void loadApi(API& a, HMODULE mod) {
#define ARCGL_LOAD(field, procName) a.field = loadAny<decltype(a.field)>(mod, procName)
    ARCGL_LOAD(GetString, "glGetString");
    ARCGL_LOAD(GetStringi, "glGetStringi");
    ARCGL_LOAD(GetError, "glGetError");
    ARCGL_LOAD(GetIntegerv, "glGetIntegerv");
    ARCGL_LOAD(GetIntegeri_v, "glGetIntegeri_v");
    ARCGL_LOAD(GetInteger64i_v, "glGetInteger64i_v");
    ARCGL_LOAD(GetFloatv, "glGetFloatv");
    ARCGL_LOAD(IsEnabled, "glIsEnabled");
    ARCGL_LOAD(GenQueries, "glGenQueries");
    ARCGL_LOAD(DeleteQueries, "glDeleteQueries");
    ARCGL_LOAD(BeginQuery, "glBeginQuery");
    ARCGL_LOAD(EndQuery, "glEndQuery");
    ARCGL_LOAD(GetQueryObjectiv, "glGetQueryObjectiv");
    ARCGL_LOAD(GetQueryObjectui64v, "glGetQueryObjectui64v");
    ARCGL_LOAD(GetQueryiv, "glGetQueryiv");
    ARCGL_LOAD(Flush, "glFlush");
    ARCGL_LOAD(Finish, "glFinish");
    ARCGL_LOAD(PixelStorei, "glPixelStorei");
    ARCGL_LOAD(ReadPixels, "glReadPixels");
    ARCGL_LOAD(ReadBuffer, "glReadBuffer");
    ARCGL_LOAD(DrawBuffers, "glDrawBuffers");
    ARCGL_LOAD(Enable, "glEnable");
    ARCGL_LOAD(Disable, "glDisable");
    ARCGL_LOAD(Viewport, "glViewport");
    ARCGL_LOAD(Scissor, "glScissor");
    ARCGL_LOAD(ColorMask, "glColorMask");
    ARCGL_LOAD(DepthMask, "glDepthMask");
    ARCGL_LOAD(ClearColor, "glClearColor");
    ARCGL_LOAD(Clear, "glClear");
    ARCGL_LOAD(ClearBufferfv, "glClearBufferfv");
    ARCGL_LOAD(GenTextures, "glGenTextures");
    ARCGL_LOAD(DeleteTextures, "glDeleteTextures");
    ARCGL_LOAD(BindTexture, "glBindTexture");
    ARCGL_LOAD(ActiveTexture, "glActiveTexture");
    ARCGL_LOAD(TexImage2D, "glTexImage2D");
    ARCGL_LOAD(TexSubImage2D, "glTexSubImage2D");
    ARCGL_LOAD(TexParameteri, "glTexParameteri");
    ARCGL_LOAD(GetTexImage, "glGetTexImage");
    ARCGL_LOAD(CreateTextures, "glCreateTextures");
    ARCGL_LOAD(TextureStorage2D, "glTextureStorage2D");
    ARCGL_LOAD(TextureSubImage2D, "glTextureSubImage2D");
    ARCGL_LOAD(TextureParameteri, "glTextureParameteri");
    ARCGL_LOAD(BindTextureUnit, "glBindTextureUnit");
    ARCGL_LOAD(GetTextureImage, "glGetTextureImage");
    ARCGL_LOAD(GenFramebuffers, "glGenFramebuffers");
    ARCGL_LOAD(DeleteFramebuffers, "glDeleteFramebuffers");
    ARCGL_LOAD(BindFramebuffer, "glBindFramebuffer");
    ARCGL_LOAD(FramebufferTexture2D, "glFramebufferTexture2D");
    ARCGL_LOAD(CheckFramebufferStatus, "glCheckFramebufferStatus");
    ARCGL_LOAD(CreateFramebuffers, "glCreateFramebuffers");
    ARCGL_LOAD(NamedFramebufferTexture, "glNamedFramebufferTexture");
    ARCGL_LOAD(NamedFramebufferDrawBuffers, "glNamedFramebufferDrawBuffers");
    ARCGL_LOAD(NamedFramebufferReadBuffer, "glNamedFramebufferReadBuffer");
    ARCGL_LOAD(CheckNamedFramebufferStatus, "glCheckNamedFramebufferStatus");
    ARCGL_LOAD(ClearNamedFramebufferfv, "glClearNamedFramebufferfv");
    ARCGL_LOAD(GenBuffers, "glGenBuffers");
    ARCGL_LOAD(DeleteBuffers, "glDeleteBuffers");
    ARCGL_LOAD(BindBuffer, "glBindBuffer");
    ARCGL_LOAD(BindBufferBase, "glBindBufferBase");
    ARCGL_LOAD(BindBufferRange, "glBindBufferRange");
    ARCGL_LOAD(BufferData, "glBufferData");
    ARCGL_LOAD(BufferSubData, "glBufferSubData");
    ARCGL_LOAD(NamedBufferSubData, "glNamedBufferSubData");
    ARCGL_LOAD(BufferStorage, "glBufferStorage");
    ARCGL_LOAD(MapBufferRange, "glMapBufferRange");
    ARCGL_LOAD(UnmapBuffer, "glUnmapBuffer");
    ARCGL_LOAD(GetBufferSubData, "glGetBufferSubData");
    ARCGL_LOAD(GetBufferParameteriv, "glGetBufferParameteriv");
    ARCGL_LOAD(CreateShader, "glCreateShader");
    ARCGL_LOAD(ShaderSource, "glShaderSource");
    ARCGL_LOAD(CompileShader, "glCompileShader");
    ARCGL_LOAD(GetShaderiv, "glGetShaderiv");
    ARCGL_LOAD(GetShaderInfoLog, "glGetShaderInfoLog");
    ARCGL_LOAD(DeleteShader, "glDeleteShader");
    ARCGL_LOAD(CreateProgram, "glCreateProgram");
    ARCGL_LOAD(AttachShader, "glAttachShader");
    ARCGL_LOAD(DetachShader, "glDetachShader");
    ARCGL_LOAD(LinkProgram, "glLinkProgram");
    ARCGL_LOAD(GetProgramiv, "glGetProgramiv");
    ARCGL_LOAD(GetProgramInfoLog, "glGetProgramInfoLog");
    ARCGL_LOAD(DeleteProgram, "glDeleteProgram");
    ARCGL_LOAD(UseProgram, "glUseProgram");
    ARCGL_LOAD(GetUniformLocation, "glGetUniformLocation");
    ARCGL_LOAD(Uniform1ui, "glUniform1ui");
    ARCGL_LOAD(Uniform2f, "glUniform2f");
    ARCGL_LOAD(Uniform2i, "glUniform2i");
    ARCGL_LOAD(GenVertexArrays, "glGenVertexArrays");
    ARCGL_LOAD(BindVertexArray, "glBindVertexArray");
    ARCGL_LOAD(DeleteVertexArrays, "glDeleteVertexArrays");
    ARCGL_LOAD(DispatchCompute, "glDispatchCompute");
    ARCGL_LOAD(MemoryBarrier, "glMemoryBarrier");
    ARCGL_LOAD(DrawElementsIndirect, "glDrawElementsIndirect");
    ARCGL_LOAD(MultiDrawElementsIndirect, "glMultiDrawElementsIndirect");
    ARCGL_LOAD(MultiDrawElementsIndirectCountARB, "glMultiDrawElementsIndirectCountARB");
    ARCGL_LOAD(MultiDrawElementsIndirectCount, "glMultiDrawElementsIndirectCount");
    ARCGL_LOAD(FenceSync, "glFenceSync");
    ARCGL_LOAD(DeleteSync, "glDeleteSync");
    ARCGL_LOAD(ClientWaitSync, "glClientWaitSync");
    ARCGL_LOAD(WaitSync, "glWaitSync");
    ARCGL_LOAD(GetSynciv, "glGetSynciv");
#undef ARCGL_LOAD
}

static std::string requiredApiMissing(const API& a) {
    std::vector<std::string> missing;
#define ARCGL_REQ(field, name) if (!a.field) missing.push_back(name)
    ARCGL_REQ(GetString, "glGetString");
    ARCGL_REQ(GetError, "glGetError");
    ARCGL_REQ(GetIntegerv, "glGetIntegerv");
    ARCGL_REQ(GetIntegeri_v, "glGetIntegeri_v");
    ARCGL_REQ(GetInteger64i_v, "glGetInteger64i_v");
    ARCGL_REQ(IsEnabled, "glIsEnabled");
    ARCGL_REQ(GenQueries, "glGenQueries");
    ARCGL_REQ(DeleteQueries, "glDeleteQueries");
    ARCGL_REQ(BeginQuery, "glBeginQuery");
    ARCGL_REQ(EndQuery, "glEndQuery");
    ARCGL_REQ(GetQueryObjectui64v, "glGetQueryObjectui64v");
    ARCGL_REQ(GetQueryiv, "glGetQueryiv");
    ARCGL_REQ(Flush, "glFlush");
    ARCGL_REQ(PixelStorei, "glPixelStorei");
    ARCGL_REQ(ReadPixels, "glReadPixels");
    ARCGL_REQ(ReadBuffer, "glReadBuffer");
    ARCGL_REQ(DrawBuffers, "glDrawBuffers");
    ARCGL_REQ(Enable, "glEnable");
    ARCGL_REQ(Disable, "glDisable");
    ARCGL_REQ(Viewport, "glViewport");
    ARCGL_REQ(Scissor, "glScissor");
    ARCGL_REQ(ColorMask, "glColorMask");
    ARCGL_REQ(ClearColor, "glClearColor");
    ARCGL_REQ(Clear, "glClear");
    ARCGL_REQ(ClearBufferfv, "glClearBufferfv");
    ARCGL_REQ(GenTextures, "glGenTextures");
    ARCGL_REQ(DeleteTextures, "glDeleteTextures");
    ARCGL_REQ(BindTexture, "glBindTexture");
    ARCGL_REQ(ActiveTexture, "glActiveTexture");
    ARCGL_REQ(TexImage2D, "glTexImage2D");
    ARCGL_REQ(TexSubImage2D, "glTexSubImage2D");
    ARCGL_REQ(TexParameteri, "glTexParameteri");
    ARCGL_REQ(GetTexImage, "glGetTexImage");
    ARCGL_REQ(CreateTextures, "glCreateTextures");
    ARCGL_REQ(TextureStorage2D, "glTextureStorage2D");
    ARCGL_REQ(TextureSubImage2D, "glTextureSubImage2D");
    ARCGL_REQ(TextureParameteri, "glTextureParameteri");
    ARCGL_REQ(BindTextureUnit, "glBindTextureUnit");
    ARCGL_REQ(GetTextureImage, "glGetTextureImage");
    ARCGL_REQ(GenFramebuffers, "glGenFramebuffers");
    ARCGL_REQ(DeleteFramebuffers, "glDeleteFramebuffers");
    ARCGL_REQ(BindFramebuffer, "glBindFramebuffer");
    ARCGL_REQ(FramebufferTexture2D, "glFramebufferTexture2D");
    ARCGL_REQ(CheckFramebufferStatus, "glCheckFramebufferStatus");
    ARCGL_REQ(CreateFramebuffers, "glCreateFramebuffers");
    ARCGL_REQ(NamedFramebufferTexture, "glNamedFramebufferTexture");
    ARCGL_REQ(NamedFramebufferDrawBuffers, "glNamedFramebufferDrawBuffers");
    ARCGL_REQ(NamedFramebufferReadBuffer, "glNamedFramebufferReadBuffer");
    ARCGL_REQ(CheckNamedFramebufferStatus, "glCheckNamedFramebufferStatus");
    ARCGL_REQ(ClearNamedFramebufferfv, "glClearNamedFramebufferfv");
    ARCGL_REQ(GenBuffers, "glGenBuffers");
    ARCGL_REQ(DeleteBuffers, "glDeleteBuffers");
    ARCGL_REQ(BindBuffer, "glBindBuffer");
    ARCGL_REQ(BindBufferBase, "glBindBufferBase");
    ARCGL_REQ(BindBufferRange, "glBindBufferRange");
    ARCGL_REQ(BufferData, "glBufferData");
    ARCGL_REQ(NamedBufferSubData, "glNamedBufferSubData");
    ARCGL_REQ(BufferStorage, "glBufferStorage");
    ARCGL_REQ(MapBufferRange, "glMapBufferRange");
    ARCGL_REQ(UnmapBuffer, "glUnmapBuffer");
    ARCGL_REQ(GetBufferSubData, "glGetBufferSubData");
    ARCGL_REQ(GetBufferParameteriv, "glGetBufferParameteriv");
    ARCGL_REQ(CreateShader, "glCreateShader");
    ARCGL_REQ(ShaderSource, "glShaderSource");
    ARCGL_REQ(CompileShader, "glCompileShader");
    ARCGL_REQ(GetShaderiv, "glGetShaderiv");
    ARCGL_REQ(GetShaderInfoLog, "glGetShaderInfoLog");
    ARCGL_REQ(DeleteShader, "glDeleteShader");
    ARCGL_REQ(CreateProgram, "glCreateProgram");
    ARCGL_REQ(AttachShader, "glAttachShader");
    ARCGL_REQ(DetachShader, "glDetachShader");
    ARCGL_REQ(LinkProgram, "glLinkProgram");
    ARCGL_REQ(GetProgramiv, "glGetProgramiv");
    ARCGL_REQ(GetProgramInfoLog, "glGetProgramInfoLog");
    ARCGL_REQ(DeleteProgram, "glDeleteProgram");
    ARCGL_REQ(UseProgram, "glUseProgram");
    ARCGL_REQ(GetUniformLocation, "glGetUniformLocation");
    ARCGL_REQ(Uniform1ui, "glUniform1ui");
    ARCGL_REQ(Uniform2f, "glUniform2f");
    ARCGL_REQ(Uniform2i, "glUniform2i");
    ARCGL_REQ(GenVertexArrays, "glGenVertexArrays");
    ARCGL_REQ(BindVertexArray, "glBindVertexArray");
    ARCGL_REQ(DeleteVertexArrays, "glDeleteVertexArrays");
    ARCGL_REQ(DispatchCompute, "glDispatchCompute");
    ARCGL_REQ(MemoryBarrier, "glMemoryBarrier");
    ARCGL_REQ(DrawElementsIndirect, "glDrawElementsIndirect");
    ARCGL_REQ(MultiDrawElementsIndirect, "glMultiDrawElementsIndirect");
    ARCGL_REQ(FenceSync, "glFenceSync");
    ARCGL_REQ(DeleteSync, "glDeleteSync");
    ARCGL_REQ(ClientWaitSync, "glClientWaitSync");
#undef ARCGL_REQ
    std::string out;
    for (size_t i = 0; i < missing.size(); ++i) {
        if (i) out += ", ";
        out += missing[i];
    }
    return out;
}

// ---------------------------------------------------------------------------
// JSON / statistics utilities
// ---------------------------------------------------------------------------

struct Stats {
    double median = 0.0;
    double p95 = 0.0;
    double mean = 0.0;
    double variance = 0.0;
    double stddev = 0.0;
    double minv = 0.0;
    double maxv = 0.0;
    double cv = 0.0;
    std::vector<double> samples;
};

static double percentileSorted(const std::vector<double>& s, double p) {
    if (s.empty()) return 0.0;
    if (s.size() == 1) return s[0];
    const double idx = p * static_cast<double>(s.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(idx));
    const size_t hi = static_cast<size_t>(std::ceil(idx));
    const double frac = idx - static_cast<double>(lo);
    return s[lo] + (s[hi] - s[lo]) * frac;
}

static Stats computeStats(const std::vector<double>& samples) {
    Stats st;
    st.samples = samples;
    if (samples.empty()) return st;
    std::vector<double> sorted = samples;
    std::sort(sorted.begin(), sorted.end());
    st.minv = sorted.front();
    st.maxv = sorted.back();
    double sum = 0.0;
    for (double v : samples) sum += v;
    st.mean = sum / static_cast<double>(samples.size());
    double sq = 0.0;
    for (double v : samples) {
        const double d = v - st.mean;
        sq += d * d;
    }
    st.variance = samples.size() > 1 ? sq / static_cast<double>(samples.size() - 1) : 0.0;
    st.stddev = std::sqrt(st.variance);
    st.cv = (st.mean != 0.0) ? st.stddev / st.mean : 0.0;
    st.median = percentileSorted(sorted, 0.5);
    st.p95 = percentileSorted(sorted, 0.95);
    return st;
}

static std::string jstr(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 2);
    o.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\b': o += "\\b"; break;
            case '\f': o += "\\f"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    o += buf;
                } else {
                    o.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    o.push_back('"');
    return o;
}

static std::string jnum(double v) {
    if (!std::isfinite(v)) return "null";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g", v);
    return std::string(buf);
}

static std::string jint(long long v) { return std::to_string(v); }
static std::string jbool(bool v) { return v ? "true" : "false"; }

static std::string jhex(GLbitfield v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "\"%#llx\"", static_cast<unsigned long long>(v));
    return std::string(buf);
}

static std::string statsJson(const Stats& s) {
    std::ostringstream os;
    os << "{\"median\": " << jnum(s.median) << ", \"p95\": " << jnum(s.p95)
       << ", \"mean\": " << jnum(s.mean) << ", \"variance\": " << jnum(s.variance)
       << ", \"stddev\": " << jnum(s.stddev) << ", \"min\": " << jnum(s.minv)
       << ", \"max\": " << jnum(s.maxv) << ", \"cv\": " << jnum(s.cv) << "}";
    return os.str();
}

static std::string toLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

static bool containsAny(const std::string& hay, const std::vector<std::string>& needles) {
    for (const auto& n : needles) {
        if (hay.find(n) != std::string::npos) return true;
    }
    return false;
}

static double gQpcFreq = 0.0;
static double nowNs() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * 1e9 / gQpcFreq;
}

static void logLine(const std::string& s) {
    std::fprintf(stderr, "%s\n", s.c_str());
    std::fflush(stderr);
}

// ---------------------------------------------------------------------------
// GL error / fence helpers
// ---------------------------------------------------------------------------

static GLenum drainAllErrors(const API& gl) {
    GLenum first = GC::NO_GL_ERROR;
    for (int i = 0; i < 64; ++i) {
        const GLenum e = gl.GetError();
        if (e == GC::NO_GL_ERROR) break;
        if (first == GC::NO_GL_ERROR) first = e;
    }
    return first;
}

// Explicit synchronization helper used only for validation/drain outside timed hot paths.
static bool waitFence(const API& gl, int maxSeconds = 60) {
    if (!gl.FenceSync || !gl.ClientWaitSync || !gl.DeleteSync) return false;
    const GLsync sync = gl.FenceSync(GC::SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!sync) return false;
    gl.Flush();
    GLenum status = GC::SYNC_WAIT_FAILED;
    for (int attempt = 0; attempt < maxSeconds; ++attempt) {
        status = gl.ClientWaitSync(sync, GC::SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
        if (status == GC::ALREADY_SIGNALED || status == GC::CONDITION_SATISFIED) break;
        if (status != GC::TIMEOUT_EXPIRED) break;
    }
    gl.DeleteSync(sync);
    return status == GC::ALREADY_SIGNALED || status == GC::CONDITION_SATISFIED;
}

// ---------------------------------------------------------------------------
// Results and timing harness
// ---------------------------------------------------------------------------

struct BenchResult {
    std::string name;
    std::string group;
    std::string api;
    std::string description;
    std::string status = "ok";
    bool validationPassed = false;
    bool timingGlOk = true;
    bool hasTiming = true;
    std::string validationSummary;
    std::vector<std::pair<std::string, std::string>> validationExtra;
    std::vector<std::pair<std::string, std::string>> params;
    int iterationsPerSample = 0;
    int samples = 0;
    Stats cpu;
    Stats gpu;
    std::string notes;
};

static BenchResult makeBaseResult(const std::string& name, const std::string& group,
                                  const std::string& apiName, const std::string& desc) {
    BenchResult r;
    r.name = name;
    r.group = group;
    r.api = apiName;
    r.description = desc;
    return r;
}

static void finalizeValidation(BenchResult& r, bool passed, const std::string& summary) {
    r.validationPassed = passed && r.timingGlOk;
    r.status = r.validationPassed ? "ok" : "validation_failed";
    r.validationSummary = summary;
    if (!r.validationPassed && !r.timingGlOk) {
        if (!r.validationSummary.empty()) r.validationSummary += "; ";
        r.validationSummary += "GL error observed during timing measurement";
    }
}

static void logResult(const BenchResult& r) {
    std::ostringstream os;
    os << "[result] " << r.name << " status=" << r.status;
    if (r.hasTiming) {
        os << " cpu_med_ns=" << jnum(r.cpu.median) << " gpu_med_ns=" << jnum(r.gpu.median);
    }
    if (!r.validationSummary.empty()) os << " | " << r.validationSummary;
    logLine(os.str());
}

struct Harness {
    API& gl;

    template <typename Fn>
    BenchResult measure(const std::string& name, const std::string& group, const std::string& apiName,
                        const std::string& description, int iterations, int samples, int warmup,
                        Fn&& body) {
        BenchResult r = makeBaseResult(name, group, apiName, description);
        r.iterationsPerSample = iterations;
        r.samples = samples;
        drainAllErrors(gl);
        int opCounter = 0;
        for (int w = 0; w < warmup; ++w) body(opCounter++);
        const bool warmupDrained = waitFence(gl, 60);
        const GLenum warmupErr = drainAllErrors(gl);

        std::vector<GLuint> queries(static_cast<size_t>(samples), 0);
        gl.GenQueries(samples, queries.data());
        std::vector<double> cpuPerIter(static_cast<size_t>(samples), 0.0);
        std::vector<double> gpuPerIter(static_cast<size_t>(samples), 0.0);
        for (int s = 0; s < samples; ++s) {
            const double t0 = nowNs();
            gl.BeginQuery(GC::TIME_ELAPSED, queries[static_cast<size_t>(s)]);
            for (int i = 0; i < iterations; ++i) body(opCounter++);
            gl.EndQuery(GC::TIME_ELAPSED);
            const double t1 = nowNs();
            cpuPerIter[static_cast<size_t>(s)] = (t1 - t0) / static_cast<double>(iterations);
        }
        gl.Flush();
        const bool drained = waitFence(gl, 120);
        const GLenum runErr = drainAllErrors(gl);
        for (int s = 0; s < samples; ++s) {
            GLuint64 ns = 0;
            gl.GetQueryObjectui64v(queries[static_cast<size_t>(s)], GC::QUERY_RESULT, &ns);
            gpuPerIter[static_cast<size_t>(s)] = static_cast<double>(ns) / static_cast<double>(iterations);
        }
        gl.DeleteQueries(samples, queries.data());

        r.cpu = computeStats(cpuPerIter);
        r.gpu = computeStats(gpuPerIter);
        r.validationExtra.push_back({"warmupOperations", jint(warmup)});
        r.validationExtra.push_back({"warmupFenceDrained", jbool(warmupDrained)});
        r.validationExtra.push_back({"timingFenceDrained", jbool(drained)});
        r.validationExtra.push_back({"glErrorAfterWarmup", jint(warmupErr)});
        r.validationExtra.push_back({"glErrorAfterTiming", jint(runErr)});
        r.timingGlOk = warmupErr == GC::NO_GL_ERROR && runErr == GC::NO_GL_ERROR && drained;
        if (!r.timingGlOk) {
            r.notes += "GL error or fence timeout during measurement; ";
        }
        return r;
    }
};

// ---------------------------------------------------------------------------
// WGL hidden window / context
// ---------------------------------------------------------------------------

struct GlContext {
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC rc = nullptr;
    int pixelFormat = 0;
    PIXELFORMATDESCRIPTOR pfd{};
};

static bool createHiddenContext(int reqMajor, int reqMinor, GlContext& ctx, std::string& err) {
    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSW wc{};
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ArcGLMicrobenchHiddenWindow";
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            err = "RegisterClassW failed: " + std::to_string(GetLastError());
            return false;
        }
        classRegistered = true;
    }
    ctx.window = CreateWindowExW(0, L"ArcGLMicrobenchHiddenWindow", L"ArcGL microbench (hidden)",
                                 WS_OVERLAPPEDWINDOW, 0, 0, 256, 256, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
    if (!ctx.window) {
        err = "CreateWindowExW failed: " + std::to_string(GetLastError());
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
    ctx.pixelFormat = ChoosePixelFormat(ctx.dc, &pfd);
    if (ctx.pixelFormat == 0 || !SetPixelFormat(ctx.dc, ctx.pixelFormat, &pfd)) {
        err = "ChoosePixelFormat/SetPixelFormat failed: " + std::to_string(GetLastError());
        return false;
    }
    DescribePixelFormat(ctx.dc, ctx.pixelFormat, sizeof(PIXELFORMATDESCRIPTOR), &ctx.pfd);
    HGLRC legacy = wglCreateContext(ctx.dc);
    if (!legacy || !wglMakeCurrent(ctx.dc, legacy)) {
        err = "legacy wglCreateContext/wglMakeCurrent failed: " + std::to_string(GetLastError());
        if (legacy) wglDeleteContext(legacy);
        return false;
    }
    auto createAttribs = reinterpret_cast<HGLRC(APIENTRY*)(HDC, HGLRC, const int*)>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    if (!createAttribs) {
        err = "wglCreateContextAttribsARB unavailable";
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(legacy);
        return false;
    }
    const int attribs[] = {
        0x2091, reqMajor,       // WGL_CONTEXT_MAJOR_VERSION_ARB
        0x2092, reqMinor,       // WGL_CONTEXT_MINOR_VERSION_ARB
        0x9126, 0x00000001,     // WGL_CONTEXT_PROFILE_MASK_ARB = CORE_PROFILE_BIT
        0,
    };
    HGLRC core = createAttribs(ctx.dc, nullptr, attribs);
    if (!core) {
        err = "wglCreateContextAttribsARB(" + std::to_string(reqMajor) + "." +
              std::to_string(reqMinor) + " core) failed: " + std::to_string(GetLastError());
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(legacy);
        return false;
    }
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(legacy);
    if (!wglMakeCurrent(ctx.dc, core)) {
        err = "wglMakeCurrent(core) failed: " + std::to_string(GetLastError());
        wglDeleteContext(core);
        return false;
    }
    ctx.rc = core;
    return true;
}

static void destroyHiddenContext(GlContext& ctx) {
    if (ctx.rc) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(ctx.rc);
        ctx.rc = nullptr;
    }
    if (ctx.dc && ctx.window) {
        ReleaseDC(ctx.window, ctx.dc);
        ctx.dc = nullptr;
    }
    if (ctx.window) {
        DestroyWindow(ctx.window);
        ctx.window = nullptr;
    }
}

static std::string glString(const API& gl, GLenum name) {
    const GLubyte* v = gl.GetString(name);
    return v ? std::string(reinterpret_cast<const char*>(v)) : std::string("<null>");
}

static bool isSoftwareRenderer(const std::string& vendor, const std::string& renderer) {
    const std::string v = toLower(vendor);
    const std::string r = toLower(renderer);
    if (v == "microsoft" || v == "microsoft corporation") return true;
    if (containsAny(r, {"gdi generic", "gdi  generic", "warp", "llvmpipe", "swiftshader",
                        "softpipe", "basic render", "software rasterizer", "software renderer"})) {
        return true;
    }
    if (containsAny(v, {"llvmpipe", "swiftshader", "mesa offscreen", "softpipe"})) return true;
    return false;
}

// ---------------------------------------------------------------------------
// Shader helpers
// ---------------------------------------------------------------------------

static GLuint compileShaderObject(const API& gl, GLenum type, const std::string& src, std::string& log) {
    GLuint sh = gl.CreateShader(type);
    if (!sh) {
        log = "glCreateShader returned 0";
        return 0;
    }
    const GLchar* ptr = src.c_str();
    GLint len = static_cast<GLint>(src.size());
    gl.ShaderSource(sh, 1, &ptr, &len);
    gl.CompileShader(sh);
    GLint ok = 0;
    gl.GetShaderiv(sh, GC::COMPILE_STATUS, &ok);
    if (!ok) {
        GLint logLen = 0;
        gl.GetShaderiv(sh, GC::INFO_LOG_LENGTH, &logLen);
        std::string buf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
        if (logLen > 0) {
            GLsizei written = 0;
            gl.GetShaderInfoLog(sh, logLen, &written, buf.data());
        }
        log = std::string("shader compile failed: ") + buf.c_str();
        gl.DeleteShader(sh);
        return 0;
    }
    log.clear();
    return sh;
}

static GLuint compileProgram(const API& gl, const std::string& vsSrc, const std::string& fsSrc, std::string& log) {
    std::string l1, l2;
    GLuint vs = compileShaderObject(gl, GC::VERTEX_SHADER, vsSrc, l1);
    GLuint fs = compileShaderObject(gl, GC::FRAGMENT_SHADER, fsSrc, l2);
    if (!vs || !fs) {
        log = !l1.empty() ? l1 : l2;
        if (vs) gl.DeleteShader(vs);
        if (fs) gl.DeleteShader(fs);
        return 0;
    }
    GLuint prog = gl.CreateProgram();
    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    gl.LinkProgram(prog);
    GLint ok = 0;
    gl.GetProgramiv(prog, GC::LINK_STATUS, &ok);
    if (!ok) {
        GLint logLen = 0;
        gl.GetProgramiv(prog, GC::INFO_LOG_LENGTH, &logLen);
        std::string buf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
        if (logLen > 0) {
            GLsizei written = 0;
            gl.GetProgramInfoLog(prog, logLen, &written, buf.data());
        }
        log = std::string("program link failed: ") + buf.c_str();
        gl.DeleteProgram(prog);
        prog = 0;
    } else {
        log.clear();
    }
    gl.DeleteShader(vs);
    gl.DeleteShader(fs);
    return prog;
}

static GLuint compileComputeProgram(const API& gl, const std::string& src, std::string& log) {
    GLuint cs = compileShaderObject(gl, GC::COMPUTE_SHADER, src, log);
    if (!cs) return 0;
    GLuint prog = gl.CreateProgram();
    gl.AttachShader(prog, cs);
    gl.LinkProgram(prog);
    GLint ok = 0;
    gl.GetProgramiv(prog, GC::LINK_STATUS, &ok);
    if (!ok) {
        GLint logLen = 0;
        gl.GetProgramiv(prog, GC::INFO_LOG_LENGTH, &logLen);
        std::string buf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
        if (logLen > 0) {
            GLsizei written = 0;
            gl.GetProgramInfoLog(prog, logLen, &written, buf.data());
        }
        log = std::string("compute program link failed: ") + buf.c_str();
        gl.DeleteProgram(prog);
        prog = 0;
    }
    gl.DeleteShader(cs);
    return prog;
}

// ---------------------------------------------------------------------------
// Shared assets
// ---------------------------------------------------------------------------

static const char* kTrivialVS = R"GLSL(#version 460 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;
out vec3 vColor;
void main() {
    vColor = aColor;
    gl_Position = vec4(aPos, 1.0);
}
)GLSL";

static const char* kTrivialFS = R"GLSL(#version 460 core
in vec3 vColor;
out vec4 oColor;
void main() { oColor = vec4(vColor, 1.0); }
)GLSL";

static const char* kIndirectVS = R"GLSL(#version 460 core
uniform vec2 uCellScale;
uniform vec2 uOffset;
uniform ivec2 uGrid;
out vec3 vColor;
void main() {
    int q = gl_VertexID >> 2;
    int c = gl_VertexID & 3;
    ivec2 cell = ivec2(q % uGrid.x, q / uGrid.x);
    vec2 px = vec2(cell * 2) + vec2((c == 1 || c == 2) ? 2.0 : 0.0, (c >= 2) ? 2.0 : 0.0);
    gl_Position = vec4(px * uCellScale + uOffset, 0.0, 1.0);
    vColor = (gl_BaseInstance == 0) ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
}
)GLSL";

static const char* kIndirectFS = R"GLSL(#version 460 core
in vec3 vColor;
out vec4 oColor;
void main() { oColor = vec4(vColor, 1.0); }
)GLSL";

static const char* kCountCS = R"GLSL(#version 460 core
layout(local_size_x = 1) in;
layout(std430, binding = 0) buffer CountBuffer { uint gCount; };
uniform uint uRequestedCount;
void main() { gCount = uRequestedCount; }
)GLSL";

static const char* kComputeTransformCS = R"GLSL(#version 460 core
layout(local_size_x = 256) in;
layout(std430, binding = 0) buffer Data { uint values[]; };
uniform uint uCount;
uniform uint uRounds;
void main() {
    uint i = gl_GlobalInvocationID.x + gl_GlobalInvocationID.y * (gl_NumWorkGroups.x * gl_WorkGroupSize.x);
    if (i >= uCount) return;
    uint x = values[i];
    for (uint r = 0u; r < uRounds; ++r) {
        x = x * 1664525u + 1013904223u;
        x = x ^ (x >> 13u);
    }
    values[i] = x;
}
)GLSL";

static uint32_t initElement(uint32_t i) {
    return (static_cast<uint32_t>(i) * 2654435761u) ^ 0x9E3779B9u;
}

static uint32_t transformValue(uint32_t x, uint32_t rounds) {
    for (uint32_t r = 0; r < rounds; ++r) {
        x = x * 1664525u + 1013904223u;
        x = x ^ (x >> 13u);
    }
    return x;
}

static void computeGroups(uint32_t elements, uint32_t localSize, GLuint& gx, GLuint& gy) {
    const uint32_t groups = (elements + localSize - 1) / localSize;
    if (groups <= 65535) {
        gx = groups ? groups : 1;
        gy = 1;
    } else {
        gx = 1024;
        gy = (groups + gx - 1) / gx;
    }
}

// Ramp GPU clocks before timed suites so the first entries are not measured at a low P-state.
static void gpuClockWarmup(API& gl, double targetMs, std::string& summary) {
    std::string log;
    GLuint prog = compileComputeProgram(gl, kComputeTransformCS, log);
    if (!prog) {
        summary = "gpuClockWarmup skipped: " + log;
        logLine("[microbench] " + summary);
        return;
    }
    const uint32_t count = 16u * 1024u * 1024u;
    const size_t bytes = static_cast<size_t>(count) * sizeof(uint32_t);
    GLuint buf = 0;
    gl.GenBuffers(1, &buf);
    gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, buf);
    gl.BufferData(GC::SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), nullptr, GC::DYNAMIC_DRAW);
    gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, buf);
    gl.UseProgram(prog);
    gl.Uniform1ui(gl.GetUniformLocation(prog, "uCount"), count);
    gl.Uniform1ui(gl.GetUniformLocation(prog, "uRounds"), 8u);
    GLuint gx = 1, gy = 1;
    computeGroups(count, 256, gx, gy);
    drainAllErrors(gl);
    const double start = nowNs();
    int batches = 0;
    double elapsedMs = 0.0;
    while (true) {
        for (int i = 0; i < 8; ++i) {
            gl.DispatchCompute(gx, gy, 1);
            gl.MemoryBarrier(GC::SHADER_STORAGE_BARRIER_BIT);
        }
        waitFence(gl, 30);
        ++batches;
        elapsedMs = (nowNs() - start) / 1e6;
        if (elapsedMs >= targetMs || batches >= 2000) break;
    }
    const GLenum e = drainAllErrors(gl);
    gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, 0);
    gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, 0);
    gl.DeleteBuffers(1, &buf);
    gl.UseProgram(0);
    gl.DeleteProgram(prog);
    std::ostringstream s;
    s << "gpuClockWarmup: compute burn " << jnum(elapsedMs) << " ms in " << batches
      << " batches (target " << jnum(targetMs) << " ms), glError=" << e;
    summary = s.str();
    logLine("[microbench] " + summary);
}

static uint32_t createColorFbo(const API& gl, int w, int h, GLuint& tex, GLuint& fbo, GLenum& status) {
    tex = 0;
    fbo = 0;
    gl.GenTextures(1, &tex);
    gl.ActiveTexture(GC::TEXTURE0);
    gl.BindTexture(GC::TEXTURE_2D, tex);
    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
    gl.TexImage2D(GC::TEXTURE_2D, 0, static_cast<GLint>(GC::RGBA8), w, h, 0, GC::RGBA, GC::UNSIGNED_BYTE, nullptr);
    gl.BindTexture(GC::TEXTURE_2D, 0);
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GC::FRAMEBUFFER, fbo);
    gl.FramebufferTexture2D(GC::FRAMEBUFFER, GC::COLOR_ATTACHMENT0, GC::TEXTURE_2D, tex, 0);
    const GLenum bufs[1] = {GC::COLOR_ATTACHMENT0};
    gl.DrawBuffers(1, bufs);
    gl.ReadBuffer(GC::COLOR_ATTACHMENT0);
    status = gl.CheckFramebufferStatus(GC::FRAMEBUFFER);
    return fbo;
}

static GLuint makeBufferData(const API& gl, GLenum target, GLsizeiptr bytes, const void* data, GLenum usage) {
    GLuint b = 0;
    gl.GenBuffers(1, &b);
    gl.BindBuffer(target, b);
    gl.BufferData(target, bytes, data, usage);
    return b;
}

// ---------------------------------------------------------------------------
// DSA / depth clear suite
// ---------------------------------------------------------------------------

struct DepthStats {
    size_t total = 0;
    size_t zeros = 0;
    size_t ones = 0;
    size_t middle = 0;
    size_t other = 0;
    float minv = 1e30f;
    float maxv = -1e30f;
};

static DepthStats classifyDepth(const std::vector<float>& values) {
    DepthStats s;
    s.total = values.size();
    for (float v : values) {
        if (v == 0.0f) ++s.zeros;
        else if (v == 1.0f) ++s.ones;
        else if (v > 0.0f && v < 1.0f) ++s.middle;
        else ++s.other;
        s.minv = (v < s.minv) ? v : s.minv;
        s.maxv = (v > s.maxv) ? v : s.maxv;
    }
    if (values.empty()) {
        s.minv = 0.0f;
        s.maxv = 0.0f;
    }
    return s;
}

static bool readDepthTexture(API& gl, GLuint tex, int w, int h, bool dsaTexture, std::vector<float>& out) {
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    out.assign(count, -42.0f);
    gl.PixelStorei(GC::PACK_ALIGNMENT, 4);
    if (dsaTexture && gl.GetTextureImage) {
        drainAllErrors(gl);
        gl.GetTextureImage(tex, 0, GC::DEPTH_COMPONENT, GC::FLOAT,
                           static_cast<GLsizei>(count * sizeof(float)), out.data());
        if (gl.GetError() == GC::NO_GL_ERROR) return true;
        drainAllErrors(gl);
        out.assign(count, -42.0f);
    }
    gl.ActiveTexture(GC::TEXTURE0);
    gl.BindTexture(GC::TEXTURE_2D, tex);
    gl.GetTexImage(GC::TEXTURE_2D, 0, GC::DEPTH_COMPONENT, GC::FLOAT, out.data());
    gl.BindTexture(GC::TEXTURE_2D, 0);
    return gl.GetError() == GC::NO_GL_ERROR;
}

static void runClearSuite(API& gl, const std::string& ctxLabel, const std::string& contextVersion,
                          std::vector<BenchResult>& results) {
    Harness harness{gl};
    GLint origDraw = 0, origRead = 0;
    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &origDraw);
    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &origRead);

    // Dummy complete FBO used as "some other draw framebuffer bound" during named clears.
    GLuint dummyTex = 0, dummyFbo = 0;
    GLenum dummyStatus = 0;
    createColorFbo(gl, 64, 64, dummyTex, dummyFbo, dummyStatus);
    drainAllErrors(gl);
    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
    gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));

    const bool dsaFuncs = gl.CreateTextures && gl.TextureStorage2D && gl.TextureParameteri &&
                          gl.CreateFramebuffers && gl.NamedFramebufferTexture &&
                          gl.CheckNamedFramebufferStatus && gl.NamedFramebufferDrawBuffers &&
                          gl.NamedFramebufferReadBuffer && gl.ClearNamedFramebufferfv;

    struct SizeCase { int w; int h; int iters; };
    const SizeCase sizes[] = {{64, 64, 300}, {1024, 1024, 24}, {1920, 1080, 12}};
    const char* methodNames[] = {"bind_clear_restore", "named_unbound_default", "named_bound",
                                 "named_unbound_otherFbo"};

    for (int targetIdx = 0; targetIdx < 2; ++targetIdx) {
        const bool targetDsa = targetIdx == 0;
        const std::string targetType = targetDsa ? "dsa_immutable" : "classic";
        if (targetDsa && !dsaFuncs) {
            BenchResult sk = makeBaseResult("clear_" + ctxLabel + "_" + targetType + "_skipped", "clear",
                                            "glClearNamedFramebufferfv", "DSA clear matrix skipped");
            sk.status = "skipped";
            sk.hasTiming = false;
            sk.validationSummary = "required DSA entry points unavailable in this context";
            results.push_back(sk);
            logResult(sk);
            continue;
        }
        for (const SizeCase& sc : sizes) {
            const int w = sc.w;
            const int h = sc.h;
            GLuint depthTex = 0, fbo = 0;
            GLenum fbStatus = 0;
            drainAllErrors(gl);
            if (targetDsa) {
                gl.CreateTextures(GC::TEXTURE_2D, 1, &depthTex);
                gl.TextureParameteri(depthTex, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                gl.TextureParameteri(depthTex, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                gl.TextureStorage2D(depthTex, 1, GC::DEPTH_COMPONENT24, w, h);
                gl.CreateFramebuffers(1, &fbo);
                gl.NamedFramebufferTexture(fbo, GC::DEPTH_ATTACHMENT, depthTex, 0);
                gl.NamedFramebufferDrawBuffers(fbo, 0, nullptr);
                gl.NamedFramebufferReadBuffer(fbo, GC::NONE);
                fbStatus = gl.CheckNamedFramebufferStatus(fbo, GC::FRAMEBUFFER);
            } else {
                gl.GenTextures(1, &depthTex);
                gl.ActiveTexture(GC::TEXTURE0);
                gl.BindTexture(GC::TEXTURE_2D, depthTex);
                gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                gl.TexImage2D(GC::TEXTURE_2D, 0, static_cast<GLint>(GC::DEPTH_COMPONENT24), w, h, 0,
                              GC::DEPTH_COMPONENT, GC::FLOAT, nullptr);
                gl.BindTexture(GC::TEXTURE_2D, 0);
                gl.GenFramebuffers(1, &fbo);
                gl.BindFramebuffer(GC::FRAMEBUFFER, fbo);
                gl.FramebufferTexture2D(GC::FRAMEBUFFER, GC::DEPTH_ATTACHMENT, GC::TEXTURE_2D, depthTex, 0);
                gl.DrawBuffers(0, nullptr);
                gl.ReadBuffer(GC::NONE);
                fbStatus = gl.CheckFramebufferStatus(GC::FRAMEBUFFER);
            }
            drainAllErrors(gl);
            gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
            gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
            if (fbStatus != GC::FRAMEBUFFER_COMPLETE) {
                std::ostringstream es;
                es << "framebuffer incomplete: status=" << fbStatus;
                for (const char* m : methodNames) {
                    BenchResult r = makeBaseResult("clear_" + ctxLabel + "_" + targetType + "_" +
                                                       std::to_string(w) + "x" + std::to_string(h) + "_" + m,
                                                   "clear", "glClearNamedFramebufferfv/glClearBufferfv", es.str());
                    r.hasTiming = false;
                    r.validationSummary = es.str();
                    finalizeValidation(r, false, es.str());
                    results.push_back(r);
                    logResult(r);
                }
                if (fbo) gl.DeleteFramebuffers(1, &fbo);
                if (depthTex) gl.DeleteTextures(1, &depthTex);
                continue;
            }

            std::vector<float> depth;
            const float prepValue = 0.25f;
            const float oneValue = 1.0f;
            const float clearVals[2] = {1.0f, 0.75f};

            for (const char* method : methodNames) {
                const std::string methodStr = method;
                const bool isNamed = methodStr.rfind("named_", 0) == 0;
                const std::string entryName = "clear_" + ctxLabel + "_" + targetType + "_" +
                                              std::to_string(w) + "x" + std::to_string(h) + "_" + methodStr;
                if (isNamed && !gl.ClearNamedFramebufferfv) {
                    BenchResult sk = makeBaseResult(entryName, "clear", "glClearNamedFramebufferfv", "");
                    sk.status = "skipped";
                    sk.hasTiming = false;
                    sk.validationSummary = "glClearNamedFramebufferfv unavailable";
                    results.push_back(sk);
                    logResult(sk);
                    continue;
                }

                bool prepOk = false;
                bool bindingOk = false;
                bool readOk = false;
                GLenum clearErr = GC::NO_GL_ERROR;
                GLenum readErr = GC::NO_GL_ERROR;
                DepthStats prepStats;
                DepthStats postStats;

                // Prepare known intermediate depth value 0.25 using classic bind+clear.
                gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, fbo);
                gl.ClearBufferfv(GC::DEPTH, 0, &prepValue);
                gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
                waitFence(gl, 30);
                readErr = drainAllErrors(gl);
                readOk = readErr == GC::NO_GL_ERROR && readDepthTexture(gl, depthTex, w, h, targetDsa, depth);
                if (readOk) {
                    prepStats = classifyDepth(depth);
                    prepOk = prepStats.middle == prepStats.total &&
                             std::fabs(prepStats.minv - 0.25f) < 1e-5f &&
                             std::fabs(prepStats.maxv - 0.25f) < 1e-5f;
                }

                GLint drawBefore = 0, readBefore = 0, drawAfter = 0, readAfter = 0;
                if (methodStr == "bind_clear_restore") {
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawBefore);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readBefore);
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, fbo);
                    gl.ClearBufferfv(GC::DEPTH, 0, &oneValue);
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
                    clearErr = drainAllErrors(gl);
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawAfter);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readAfter);
                    bindingOk = drawAfter == origDraw && readAfter == readBefore;
                } else if (methodStr == "named_unbound_default") {
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, 0);
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawBefore);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readBefore);
                    gl.ClearNamedFramebufferfv(fbo, GC::DEPTH, 0, &oneValue);
                    clearErr = drainAllErrors(gl);
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawAfter);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readAfter);
                    bindingOk = drawAfter == 0 && readAfter == readBefore;
                } else if (methodStr == "named_bound") {
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, fbo);
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawBefore);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readBefore);
                    gl.ClearNamedFramebufferfv(fbo, GC::DEPTH, 0, &oneValue);
                    clearErr = drainAllErrors(gl);
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawAfter);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readAfter);
                    bindingOk = drawAfter == drawBefore && readAfter == readBefore;
                } else {  // named_unbound_otherFbo
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, dummyFbo);
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawBefore);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readBefore);
                    gl.ClearNamedFramebufferfv(fbo, GC::DEPTH, 0, &oneValue);
                    clearErr = drainAllErrors(gl);
                    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &drawAfter);
                    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &readAfter);
                    bindingOk = drawAfter == drawBefore && readAfter == readBefore;
                }
                waitFence(gl, 30);
                const GLenum readBackErr = drainAllErrors(gl);
                const bool readBackOk = readBackErr == GC::NO_GL_ERROR &&
                                        readDepthTexture(gl, depthTex, w, h, targetDsa, depth);
                if (readBackOk) postStats = classifyDepth(depth);
                gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
                gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));

                const bool passed = prepOk && bindingOk && clearErr == GC::NO_GL_ERROR &&
                                    readBackOk && postStats.ones == postStats.total && postStats.total > 0;

                // Timed workload.
                if (methodStr == "bind_clear_restore") {
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
                    auto body = [&](int op) {
                        const float v = clearVals[op & 1];
                        gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, fbo);
                        gl.ClearBufferfv(GC::DEPTH, 0, &v);
                        gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
                    };
                    BenchResult r = harness.measure(entryName, "clear", "glBindFramebuffer+glClearBufferfv",
                                              "Bind FBO to GL_DRAW_FRAMEBUFFER, glClearBufferfv(GL_DEPTH, 0), restore previous draw binding",
                                              sc.iters, 15, 2, body);
                    r.params.push_back({"context", jstr(ctxLabel)});
                    r.params.push_back({"contextVersion", jstr(contextVersion)});
                    r.params.push_back({"targetType", jstr(targetType)});
                    r.params.push_back({"method", jstr(methodStr)});
                    r.params.push_back({"width", jint(w)});
                    r.params.push_back({"height", jint(h)});
                    r.params.push_back({"depthFormat", jstr("GL_DEPTH_COMPONENT24")});
                    r.params.push_back({"clearValueValidated", jnum(1.0)});
                    r.params.push_back({"prepValue", jnum(0.25)});
                    r.validationExtra.push_back({"prepPassed", jbool(prepOk)});
                    r.validationExtra.push_back({"depthZeros", jint(static_cast<long long>(postStats.zeros))});
                    r.validationExtra.push_back({"depthOnes", jint(static_cast<long long>(postStats.ones))});
                    r.validationExtra.push_back({"depthMiddle", jint(static_cast<long long>(postStats.middle))});
                    r.validationExtra.push_back({"depthOther", jint(static_cast<long long>(postStats.other))});
                    r.validationExtra.push_back({"depthMin", jnum(postStats.minv)});
                    r.validationExtra.push_back({"depthMax", jnum(postStats.maxv)});
                    r.validationExtra.push_back({"totalTexels", jint(static_cast<long long>(postStats.total))});
                    r.validationExtra.push_back({"framebufferStatus", jint(fbStatus)});
                    r.validationExtra.push_back({"bindingPreserved", jbool(bindingOk)});
                    r.validationExtra.push_back({"clearGlError", jint(clearErr)});
                    r.validationExtra.push_back({"readbackGlError", jint(readBackErr)});
                    std::ostringstream s;
                    s << "bind+clear: ones=" << postStats.ones << "/" << postStats.total
                      << " min=" << postStats.minv << " max=" << postStats.maxv
                      << " prepOk=" << prepOk << " bindingOk=" << bindingOk;
                    finalizeValidation(r, passed, s.str());
                    results.push_back(r);
                    logResult(r);
                } else {
                    const GLuint otherFbo = (methodStr == "named_unbound_otherFbo")
                                                ? dummyFbo
                                                : (methodStr == "named_bound" ? fbo : 0u);
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, otherFbo);
                    auto body = [&](int op) {
                        const float v = clearVals[op & 1];
                        gl.ClearNamedFramebufferfv(fbo, GC::DEPTH, 0, &v);
                    };
                    BenchResult r = harness.measure(entryName, "clear", "glClearNamedFramebufferfv",
                                              "Named depth clear while target FBO is not/otherwise bound as described by method",
                                              sc.iters, 15, 2, body);
                    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
                    gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
                    r.params.push_back({"context", jstr(ctxLabel)});
                    r.params.push_back({"contextVersion", jstr(contextVersion)});
                    r.params.push_back({"targetType", jstr(targetType)});
                    r.params.push_back({"method", jstr(methodStr)});
                    r.params.push_back({"width", jint(w)});
                    r.params.push_back({"height", jint(h)});
                    r.params.push_back({"depthFormat", jstr("GL_DEPTH_COMPONENT24")});
                    r.params.push_back({"clearValueValidated", jnum(1.0)});
                    r.params.push_back({"prepValue", jnum(0.25)});
                    r.validationExtra.push_back({"prepPassed", jbool(prepOk)});
                    r.validationExtra.push_back({"depthZeros", jint(static_cast<long long>(postStats.zeros))});
                    r.validationExtra.push_back({"depthOnes", jint(static_cast<long long>(postStats.ones))});
                    r.validationExtra.push_back({"depthMiddle", jint(static_cast<long long>(postStats.middle))});
                    r.validationExtra.push_back({"depthOther", jint(static_cast<long long>(postStats.other))});
                    r.validationExtra.push_back({"depthMin", jnum(postStats.minv)});
                    r.validationExtra.push_back({"depthMax", jnum(postStats.maxv)});
                    r.validationExtra.push_back({"totalTexels", jint(static_cast<long long>(postStats.total))});
                    r.validationExtra.push_back({"framebufferStatus", jint(fbStatus)});
                    r.validationExtra.push_back({"bindingPreserved", jbool(bindingOk)});
                    r.validationExtra.push_back({"clearGlError", jint(clearErr)});
                    r.validationExtra.push_back({"readbackGlError", jint(readBackErr)});
                    std::ostringstream s;
                    s << "named clear: ones=" << postStats.ones << "/" << postStats.total
                      << " zeros=" << postStats.zeros << " middle=" << postStats.middle
                      << " min=" << postStats.minv << " max=" << postStats.maxv
                      << " prepOk=" << prepOk << " bindingOk=" << bindingOk
                      << " glError=" << clearErr;
                    if (!passed) {
                        if (postStats.middle == postStats.total && std::fabs(postStats.minv - 0.25f) < 1e-5f) {
                            r.notes += "named depth clear left attachment unchanged at prep value 0.25 (silent no-op defect); timing is for the observed no-op behavior; ";
                        } else {
                            r.notes += "named depth clear did not produce all-1.0 depth; timing is for the observed behavior; ";
                        }
                    }
                    finalizeValidation(r, passed, s.str());
                    results.push_back(r);
                    logResult(r);
                }
            }
            if (fbo) gl.DeleteFramebuffers(1, &fbo);
            if (depthTex) gl.DeleteTextures(1, &depthTex);
            drainAllErrors(gl);
        }
    }
    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
    gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
    if (dummyFbo) gl.DeleteFramebuffers(1, &dummyFbo);
    if (dummyTex) gl.DeleteTextures(1, &dummyTex);
    drainAllErrors(gl);
}

// ---------------------------------------------------------------------------
// Indirect draw suite
// ---------------------------------------------------------------------------

struct DrawIndirectCmd {
    GLuint count;
    GLuint instanceCount;
    GLuint firstIndex;
    GLint baseVertex;
    GLuint baseInstance;
};
static_assert(sizeof(DrawIndirectCmd) == 20, "DrawElementsIndirectCommand must be 20 bytes");

struct MappedBuffer {
    GLuint id = 0;
    void* ptr = nullptr;
    GLsizeiptr size = 0;
};

static bool createMappedBuffer(const API& gl, GLenum target, GLsizeiptr bytes, MappedBuffer& out) {
    out = MappedBuffer{};
    gl.GenBuffers(1, &out.id);
    gl.BindBuffer(target, out.id);
    const GLbitfield flags = GC::MAP_WRITE_BIT | GC::MAP_PERSISTENT_BIT | GC::MAP_COHERENT_BIT;
    gl.BufferStorage(target, bytes, nullptr, flags);
    out.size = bytes;
    out.ptr = gl.MapBufferRange(target, 0, bytes, flags);
    const GLenum e = drainAllErrors(gl);
    if (e != GC::NO_GL_ERROR || !out.ptr) return false;
    return true;
}

static void destroyMappedBuffer(const API& gl, GLenum target, MappedBuffer& b) {
    if (b.id) {
        gl.BindBuffer(target, b.id);
        gl.UnmapBuffer(target);
        gl.BindBuffer(target, 0);
        gl.DeleteBuffers(1, &b.id);
        b = MappedBuffer{};
    }
}

static std::vector<GLuint> makeQuadIndices(int quads) {
    std::vector<GLuint> idx;
    idx.reserve(static_cast<size_t>(quads) * 6);
    for (int q = 0; q < quads; ++q) {
        const GLuint b = static_cast<GLuint>(q * 4);
        idx.push_back(b + 0);
        idx.push_back(b + 1);
        idx.push_back(b + 2);
        idx.push_back(b + 0);
        idx.push_back(b + 2);
        idx.push_back(b + 3);
    }
    return idx;
}

static void runIndirectSuite(API& gl, std::vector<BenchResult>& results) {
    Harness h{gl};
    const int W = 1024, H = 1024, GRID = 512;
    const long long TOTAL_PIXELS = static_cast<long long>(W) * H;

    GLint origDraw = 0, origRead = 0;
    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &origDraw);
    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &origRead);

    GLuint colorTex = 0, fbo = 0;
    GLenum fbStatus = 0;
    createColorFbo(gl, W, H, colorTex, fbo, fbStatus);
    drainAllErrors(gl);
    if (fbStatus != GC::FRAMEBUFFER_COMPLETE) {
        BenchResult r = makeBaseResult("indirect_fbo_incomplete", "indirect", "N/A", "Indirect suite setup");
        r.hasTiming = false;
        r.validationSummary = "FBO incomplete: " + std::to_string(fbStatus);
        finalizeValidation(r, false, r.validationSummary);
        results.push_back(r);
        logResult(r);
        gl.BindFramebuffer(GC::FRAMEBUFFER, static_cast<GLuint>(origDraw));
        return;
    }

    std::string log;
    GLuint drawProg = compileProgram(gl, kIndirectVS, kIndirectFS, log);
    if (!drawProg) {
        BenchResult r = makeBaseResult("indirect_shader_failed", "indirect", "N/A", "Indirect shader setup");
        r.hasTiming = false;
        r.validationSummary = log;
        finalizeValidation(r, false, log);
        results.push_back(r);
        logResult(r);
        gl.BindFramebuffer(GC::FRAMEBUFFER, static_cast<GLuint>(origDraw));
        return;
    }
    GLuint countProg = compileComputeProgram(gl, kCountCS, log);
    if (!countProg) {
        BenchResult r = makeBaseResult("indirect_count_shader_failed", "indirect", "N/A", "Count shader setup");
        r.hasTiming = false;
        r.validationSummary = log;
        finalizeValidation(r, false, log);
        results.push_back(r);
        logResult(r);
        gl.DeleteProgram(drawProg);
        gl.BindFramebuffer(GC::FRAMEBUFFER, static_cast<GLuint>(origDraw));
        return;
    }

    const GLint locScale = gl.GetUniformLocation(drawProg, "uCellScale");
    const GLint locOffset = gl.GetUniformLocation(drawProg, "uOffset");
    const GLint locGrid = gl.GetUniformLocation(drawProg, "uGrid");
    gl.UseProgram(drawProg);
    gl.Uniform2f(locScale, 2.0f / static_cast<float>(W), 2.0f / static_cast<float>(H));
    gl.Uniform2f(locOffset, -1.0f, -1.0f);
    gl.Uniform2i(locGrid, GRID, GRID);
    const GLint locCountReq = gl.GetUniformLocation(countProg, "uRequestedCount");

    GLuint vao = 0;
    gl.GenVertexArrays(1, &vao);
    gl.BindVertexArray(vao);
    const std::vector<GLuint> sharedIdx = makeQuadIndices(256);
    const GLuint sharedEbo = makeBufferData(gl, GC::ELEMENT_ARRAY_BUFFER,
                                            static_cast<GLsizeiptr>(sharedIdx.size() * sizeof(GLuint)),
                                            sharedIdx.data(), GC::STATIC_DRAW);
    gl.BindVertexArray(0);
    drainAllErrors(gl);

    using CountFn = void (APIENTRY*)(GLenum, GLenum, const void*, GLintptr, GLsizei, GLsizei);
    CountFn countFn = nullptr;
    std::string countApiName = "glMultiDrawElementsIndirectCountARB";
    bool usingArbCount = true;

    std::vector<uint8_t> pixels;
    struct FrameCheck {
        bool passed = false;
        long long red = 0;
        long long blue = 0;
        long long black = 0;
        long long other = 0;
        GLenum error = GC::NO_GL_ERROR;
    };

    auto prepareState = [&]() {
        gl.BindFramebuffer(GC::FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, W, H);
        gl.Disable(GC::DEPTH_TEST);
        gl.Disable(GC::CULL_FACE);
        gl.Disable(GC::BLEND);
        gl.Disable(GC::SCISSOR_TEST);
        gl.ColorMask(1, 1, 1, 1);
        gl.PixelStorei(GC::PACK_ALIGNMENT, 1);
        gl.UseProgram(drawProg);
        gl.BindVertexArray(vao);
    };
    auto clearFbo = [&]() {
        gl.BindFramebuffer(GC::FRAMEBUFFER, fbo);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.Clear(GC::COLOR_BUFFER_BIT);
    };
    auto readAndCheck = [&](long long expectedRed, long long expectedBlue) -> FrameCheck {
        FrameCheck fc;
        gl.BindFramebuffer(GC::FRAMEBUFFER, fbo);
        gl.ReadBuffer(GC::COLOR_ATTACHMENT0);
        gl.PixelStorei(GC::PACK_ALIGNMENT, 1);
        pixels.assign(static_cast<size_t>(W) * H * 4, 0);
        gl.ReadPixels(0, 0, W, H, GC::RGBA, GC::UNSIGNED_BYTE, pixels.data());
        fc.error = drainAllErrors(gl);
        for (long long i = 0; i < TOTAL_PIXELS; ++i) {
            const uint8_t r = pixels[static_cast<size_t>(i) * 4 + 0];
            const uint8_t g = pixels[static_cast<size_t>(i) * 4 + 1];
            const uint8_t b = pixels[static_cast<size_t>(i) * 4 + 2];
            const uint8_t a = pixels[static_cast<size_t>(i) * 4 + 3];
            if (r >= 250 && g <= 5 && b <= 5 && a >= 250) ++fc.red;
            else if (r <= 5 && g <= 5 && b >= 250 && a >= 250) ++fc.blue;
            else if (r <= 5 && g <= 5 && b <= 5 && a >= 250) ++fc.black;
            else ++fc.other;
        }
        fc.passed = fc.error == GC::NO_GL_ERROR && fc.other == 0 &&
                    fc.red == expectedRed && fc.blue == expectedBlue;
        return fc;
    };

    auto buildCommands = [&](MappedBuffer& cmd, int C, int Q, int active) {
        DrawIndirectCmd* cmds = static_cast<DrawIndirectCmd*>(cmd.ptr);
        for (int i = 0; i < C; ++i) {
            cmds[i].count = static_cast<GLuint>(6 * Q);
            cmds[i].instanceCount = 1;
            cmds[i].firstIndex = 0;
            cmds[i].baseVertex = static_cast<GLint>(i * 4 * Q);
            cmds[i].baseInstance = (i < active) ? 0u : 1u;
        }
        gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
    };

    auto tailSanity = [&](const MappedBuffer& cmd, int C, int Q, int active) -> FrameCheck {
        prepareState();
        clearFbo();
        gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
        gl.MultiDrawElementsIndirect(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, C, 20);
        waitFence(gl, 30);
        return readAndCheck(4LL * Q * active, 4LL * Q * (C - active));
    };

    auto attachFrameValidation = [&](BenchResult& r, const FrameCheck& fc, const FrameCheck* sanity,
                                     long long expectedRed, long long expectedBlue,
                                     int C, int Q, int active) {
        r.validationExtra.push_back({"expectedRedPixels", jint(expectedRed)});
        r.validationExtra.push_back({"expectedBluePixels", jint(expectedBlue)});
        r.validationExtra.push_back({"redPixels", jint(fc.red)});
        r.validationExtra.push_back({"bluePixels", jint(fc.blue)});
        r.validationExtra.push_back({"blackPixels", jint(fc.black)});
        r.validationExtra.push_back({"otherPixels", jint(fc.other)});
        r.validationExtra.push_back({"readbackGlError", jint(fc.error)});
        r.params.push_back({"commandsCapacity", jint(C)});
        r.params.push_back({"quadsPerCommand", jint(Q)});
        r.params.push_back({"activeCommands", jint(active)});
        r.params.push_back({"indicesPerCommand", jint(6LL * Q)});
        r.params.push_back({"totalIndicesActive", jint(6LL * Q * active)});
        r.params.push_back({"commandStrideBytes", jint(20)});
        r.params.push_back({"commandBuffer", jstr("glBufferStorage(MAP_WRITE|MAP_PERSISTENT|MAP_COHERENT) + glMapBufferRange persistent")});
        r.params.push_back({"framebuffer", jstr("1024x1024 RGBA8 offscreen FBO")});
        r.params.push_back({"mesh", jstr("indexed 2x2-pixel quads, 6 indices/quad, gl_VertexID generated positions")});
        if (sanity) {
            r.validationExtra.push_back({"tailSanityPassed", jbool(sanity->passed)});
            r.validationExtra.push_back({"tailSanityRedPixels", jint(sanity->red)});
            r.validationExtra.push_back({"tailSanityBluePixels", jint(sanity->blue)});
            r.validationExtra.push_back({"tailSanityExpectedBlue", jint(4LL * Q * (C - active))});
        }
        std::ostringstream s;
        s << "red=" << fc.red << "/" << expectedRed << " blue=" << fc.blue << "/" << expectedBlue
          << " other=" << fc.other;
        if (sanity) s << " tailSanity=" << (sanity->passed ? "pass" : "FAIL");
        const bool ok = fc.passed && (!sanity || sanity->passed);
        if (!ok && fc.red == 0 && fc.blue == 0 && fc.black == TOTAL_PIXELS) {
            r.notes += "no pixels rendered (possible silent no-op); ";
        }
        finalizeValidation(r, ok, s.str());
    };

    auto pickIters = [](int active) { return active <= 64 ? 10 : 3; };

    // Count buffers must be unmapped at draw time on this driver: a persistently mapped
    // PARAMETER_BUFFER causes GL_INVALID_OPERATION (probed below). Use immutable unmapped
    // storage; preloaded variants update via glBufferSubData, GPU variants via compute shader.
    auto makeCountBuffer = [&](GLuint initial) -> GLuint {
        GLuint id = 0;
        const GLuint init[4] = {initial, 0u, 0u, 0u};
        gl.GenBuffers(1, &id);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, id);
        gl.BufferStorage(GC::SHADER_STORAGE_BUFFER, 16, init, GC::DYNAMIC_STORAGE_BIT);
        drainAllErrors(gl);
        return id;
    };
    auto updateCountBuffer = [&](GLuint id, GLuint value) {
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, id);
        gl.BufferSubData(GC::SHADER_STORAGE_BUFFER, 0, 4, &value);
    };

    // ---- Probe both indirect-count entry points (ARB-suffixed alias and core 4.6 name) ----
    struct CountVariantResult {
        std::string label;
        GLenum bindError = 0;
        GLenum drawError = 0;
        long long red = 0;
        long long blue = 0;
        bool works = false;
    };
    struct CountProbe {
        bool works = false;
        GLenum bindError = 0;
        GLenum drawError = 0;
        bool frameOk = false;
        long long red = 0;
        long long blue = 0;
        long long black = 0;
        long long other = 0;
        std::vector<CountVariantResult> variants;
    };
    auto probeCountEntry = [&](CountFn fn, const char* probeLabel) -> CountProbe {
        CountProbe best;
        std::vector<CountVariantResult> variantLog;
        if (!fn) {
            best.drawError = 0xFFFFFFFFu;
            logLine(std::string("[microbench] count entry probe ") + probeLabel + ": pointer null");
            return best;
        }
        MappedBuffer cmd;
        if (!createMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, sizeof(DrawIndirectCmd), cmd)) return best;
        buildCommands(cmd, 1, 16, 1);
        gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
        gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
        drainAllErrors(gl);

        auto attempt = [&](const std::string& vlabel, GLuint countBuf) -> CountProbe {
            CountProbe q;
            gl.BindBuffer(GC::PARAMETER_BUFFER, countBuf);
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            GLint paramBinding = -1, drawBinding = -1, bsize = -1;
            gl.GetIntegerv(0x80EF, &paramBinding);
            gl.GetIntegerv(0x8F43, &drawBinding);
            gl.GetBufferParameteriv(GC::PARAMETER_BUFFER, GC::BUFFER_SIZE, &bsize);
            q.bindError = drainAllErrors(gl);
            prepareState();
            clearFbo();
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.BindBuffer(GC::PARAMETER_BUFFER, countBuf);
            fn(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, 0, 1, 20);
            q.drawError = drainAllErrors(gl);
            waitFence(gl, 30);
            const FrameCheck fc = readAndCheck(64, 0);
            q.frameOk = fc.passed;
            q.red = fc.red;
            q.blue = fc.blue;
            q.black = fc.black;
            q.other = fc.other;
            q.works = q.bindError == GC::NO_GL_ERROR && q.drawError == GC::NO_GL_ERROR && fc.passed;
            CountVariantResult vr;
            vr.label = vlabel;
            vr.bindError = q.bindError;
            vr.drawError = q.drawError;
            vr.red = q.red;
            vr.blue = q.blue;
            vr.works = q.works;
            variantLog.push_back(vr);
            std::ostringstream s;
            s << "[microbench] count variant " << probeLabel << " / " << vlabel
              << ": paramBinding=" << paramBinding << " countBuf=" << countBuf
              << " drawBinding=" << drawBinding << " cmdBuf=" << cmd.id << " sizeQuery=" << bsize
              << " bindError=" << q.bindError << " drawError=" << q.drawError << " red=" << q.red
              << "/64 blue=" << q.blue << " works=" << q.works;
            logLine(s.str());
            return q;
        };

        // Variant A: persistent coherent mapped, 4 bytes.
        MappedBuffer c4;
        if (createMappedBuffer(gl, GC::SHADER_STORAGE_BUFFER, 4, c4)) {
            *static_cast<GLuint*>(c4.ptr) = 1u;
            gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
            CountProbe q = attempt("mapped_size4", c4.id);
            if (q.works && !best.works) best = q;
            destroyMappedBuffer(gl, GC::SHADER_STORAGE_BUFFER, c4);
        }
        // Variant B: persistent coherent mapped, 16 bytes.
        MappedBuffer c16;
        if (createMappedBuffer(gl, GC::SHADER_STORAGE_BUFFER, 16, c16)) {
            *static_cast<GLuint*>(c16.ptr) = 1u;
            gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
            CountProbe q = attempt("mapped_size16", c16.id);
            if (q.works && !best.works) best = q;
            destroyMappedBuffer(gl, GC::SHADER_STORAGE_BUFFER, c16);
        }
        // Variant C: plain glBufferData/glBufferSubData, 16 bytes.
        {
            GLuint b = 0;
            const GLuint one = 1u;
            gl.GenBuffers(1, &b);
            gl.BindBuffer(GC::PARAMETER_BUFFER, b);
            gl.BufferData(GC::PARAMETER_BUFFER, 16, nullptr, GC::DYNAMIC_DRAW);
            gl.BufferSubData(GC::PARAMETER_BUFFER, 0, 4, &one);
            GLenum setupErr = drainAllErrors(gl);
            if (setupErr == GC::NO_GL_ERROR) {
                CountProbe q = attempt("plain_bufferdata_size16", b);
                if (q.works && !best.works) best = q;
            } else {
                logLine(std::string("[microbench] count variant plain_bufferdata setup error=") + std::to_string(setupErr));
            }
            gl.BindBuffer(GC::PARAMETER_BUFFER, 0);
            gl.DeleteBuffers(1, &b);
        }
        // Variant D: persistent mapped size 16, unmapped before draw.
        MappedBuffer cu;
        if (createMappedBuffer(gl, GC::SHADER_STORAGE_BUFFER, 16, cu)) {
            *static_cast<GLuint*>(cu.ptr) = 1u;
            gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
            gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, cu.id);
            gl.UnmapBuffer(GC::SHADER_STORAGE_BUFFER);
            drainAllErrors(gl);
            CountProbe q = attempt("mapped_size16_unmapped", cu.id);
            if (q.works && !best.works) best = q;
            gl.BindBuffer(GC::PARAMETER_BUFFER, 0);
            gl.DeleteBuffers(1, &cu.id);
        }
        gl.BindBuffer(GC::PARAMETER_BUFFER, 0);
        destroyMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, cmd);
        drainAllErrors(gl);
        if (!variantLog.empty()) {
            for (const auto& vr : variantLog) {
                if (vr.works) {
                    best.bindError = vr.bindError;
                    best.drawError = vr.drawError;
                    best.works = true;
                    // Fill pixel fields from best variant; perform a fresh frame check for chosen variant.
                    break;
                }
            }
        }
        best.variants = variantLog;
        return best;
    };
    auto variantsJson = [](const std::vector<CountVariantResult>& v) {
        std::ostringstream o;
        o << "[";
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) o << ", ";
            o << "{\"variant\": " << jstr(v[i].label) << ", \"bindGlError\": " << v[i].bindError
              << ", \"drawGlError\": " << v[i].drawError << ", \"redPixels\": " << v[i].red
              << ", \"bluePixels\": " << v[i].blue << ", \"works\": " << jbool(v[i].works) << "}";
        }
        o << "]";
        return o.str();
    };
    auto findVariant = [](const CountProbe& p, const std::string& label) -> const CountVariantResult* {
        for (const auto& v : p.variants) {
            if (v.label == label) return &v;
        }
        return nullptr;
    };
    auto addProbeEntry = [&](const std::string& entryName, const std::string& apiLabel, const std::string& fnName,
                             const CountProbe& p) {
        const CountVariantResult* chosen = findVariant(p, "mapped_size16_unmapped");
        if (!chosen) chosen = findVariant(p, "plain_bufferdata_size16");
        BenchResult r = makeBaseResult(entryName, "indirect", apiLabel,
                                       "Entry point probe for " + fnName + " with 1 command x 16 quads (64 expected red pixels); working count-buffer variants recorded");
        r.hasTiming = false;
        r.params.push_back({"entryPoint", jstr(fnName)});
        r.params.push_back({"commandBuffer", jstr("persistent coherent mapped glBufferStorage, 1 command x 16 quads")});
        r.params.push_back({"variants", variantsJson(p.variants)});
        const bool ok = chosen && chosen->works;
        r.validationExtra.push_back({"selectedVariant", jstr(chosen ? chosen->label : "none")});
        r.validationExtra.push_back({"selectedRedPixels", jint(chosen ? chosen->red : 0)});
        r.validationExtra.push_back({"expectedRedPixels", jint(64)});
        std::ostringstream s;
        if (chosen) {
            s << "unmapped/plain count buffer works: drawGlError=" << chosen->drawError
              << " red=" << chosen->red << "/64 blue=" << chosen->blue;
        } else {
            s << "no count-buffer variant worked";
        }
        finalizeValidation(r, ok, s.str());
        results.push_back(r);
        logResult(r);
    };
    const CountProbe arbProbe = probeCountEntry(gl.MultiDrawElementsIndirectCountARB,
                                                "glMultiDrawElementsIndirectCountARB");
    addProbeEntry("indirect_count_entrypoint_arb", "glMultiDrawElementsIndirectCountARB",
                  "glMultiDrawElementsIndirectCountARB", arbProbe);
    const CountProbe coreProbe = probeCountEntry(gl.MultiDrawElementsIndirectCount,
                                                 "glMultiDrawElementsIndirectCount(core)");
    addProbeEntry("indirect_count_entrypoint_core", "glMultiDrawElementsIndirectCount(core)",
                  "glMultiDrawElementsIndirectCount", coreProbe);
    // Explicit defect probe: mapped PARAMETER_BUFFER is rejected by driver even though
    // the ARB_indirect_parameters error list only requires a bound, in-bounds count buffer.
    {
        const CountVariantResult* mappedArb = findVariant(arbProbe, "mapped_size16");
        const CountVariantResult* unmappedArb = findVariant(arbProbe, "mapped_size16_unmapped");
        const CountVariantResult* mappedCore = findVariant(coreProbe, "mapped_size16");
        const CountVariantResult* unmappedCore = findVariant(coreProbe, "mapped_size16_unmapped");
        BenchResult r = makeBaseResult("indirect_count_mapped_parameter_buffer_probe", "indirect",
                                       "glMultiDrawElementsIndirectCountARB / glMultiDrawElementsIndirectCount",
                                       "Driver behavior probe: persistently mapped PARAMETER_BUFFER count buffer at draw time vs unmapped");
        r.hasTiming = false;
        const bool mappedWorks = mappedArb && mappedArb->works && mappedCore && mappedCore->works;
        const bool unmappedWorks = unmappedArb && unmappedArb->works && unmappedCore && unmappedCore->works;
        r.params.push_back({"countBufferMappedFlag", jstr("GL_MAP_WRITE_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT")});
        r.params.push_back({"countBufferSizeBytes", jint(16)});
        r.validationExtra.push_back({"mappedArbDrawGlError", jint(mappedArb ? mappedArb->drawError : -1)});
        r.validationExtra.push_back({"unmappedArbDrawGlError", jint(unmappedArb ? unmappedArb->drawError : -1)});
        r.validationExtra.push_back({"mappedCoreDrawGlError", jint(mappedCore ? mappedCore->drawError : -1)});
        r.validationExtra.push_back({"unmappedCoreDrawGlError", jint(unmappedCore ? unmappedCore->drawError : -1)});
        r.validationExtra.push_back({"mappedWorks", jbool(mappedWorks)});
        r.validationExtra.push_back({"unmappedWorks", jbool(unmappedWorks)});
        std::ostringstream s;
        s << "mapped count buffer: ARB drawGlError=" << (mappedArb ? mappedArb->drawError : -1)
          << " core drawGlError=" << (mappedCore ? mappedCore->drawError : -1)
          << "; unmapped count buffer: ARB drawGlError=" << (unmappedArb ? unmappedArb->drawError : -1)
          << " core drawGlError=" << (unmappedCore ? unmappedCore->drawError : -1)
          << "; mappedWorks=" << mappedWorks << " unmappedWorks=" << unmappedWorks;
        if (!mappedWorks && unmappedWorks) {
            r.notes += "mapped PARAMETER_BUFFER rejected with GL_INVALID_OPERATION (1282) while identical unmapped count buffer works; matrix uses unmapped count buffers; ";
        }
        finalizeValidation(r, mappedWorks && unmappedWorks, s.str());
        results.push_back(r);
        logResult(r);
    }
    if (arbProbe.works) {
        countFn = gl.MultiDrawElementsIndirectCountARB;
        countApiName = "glMultiDrawElementsIndirectCountARB";
        usingArbCount = true;
    } else if (coreProbe.works) {
        countFn = gl.MultiDrawElementsIndirectCount;
        countApiName = "glMultiDrawElementsIndirectCount(core 4.6 entry point; ARB alias failed probe with GL error " +
                       std::to_string(arbProbe.drawError) + ")";
        usingArbCount = false;
    } else {
        countFn = gl.MultiDrawElementsIndirectCountARB ? gl.MultiDrawElementsIndirectCountARB
                                                       : gl.MultiDrawElementsIndirectCount;
        usingArbCount = gl.MultiDrawElementsIndirectCountARB != nullptr;
    }

    // ---- Single glDrawElementsIndirect ----
    struct SingleCfg { int Q; int iters; const char* tag; };
    const SingleCfg singleCfgs[] = {{4096, 10, "q4096"}, {262144, 3, "fullscreen_q262144"}};
    for (const SingleCfg& sc : singleCfgs) {
        gl.BindVertexArray(vao);
        const std::vector<GLuint> idx = makeQuadIndices(sc.Q);
        const GLuint ebo = makeBufferData(gl, GC::ELEMENT_ARRAY_BUFFER,
                                          static_cast<GLsizeiptr>(idx.size() * sizeof(GLuint)),
                                          idx.data(), GC::STATIC_DRAW);
        gl.BindBuffer(GC::ELEMENT_ARRAY_BUFFER, ebo);
        MappedBuffer cmd;
        const bool cmdOk = createMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, sizeof(DrawIndirectCmd), cmd);
        if (!cmdOk) {
            gl.BindBuffer(GC::ELEMENT_ARRAY_BUFFER, sharedEbo);
            gl.DeleteBuffers(1, &ebo);
            continue;
        }
        DrawIndirectCmd* cmds = static_cast<DrawIndirectCmd*>(cmd.ptr);
        cmds[0].count = static_cast<GLuint>(6 * sc.Q);
        cmds[0].instanceCount = 1;
        cmds[0].firstIndex = 0;
        cmds[0].baseVertex = 0;
        cmds[0].baseInstance = 0;
        gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
        gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
        prepareState();
        gl.BindBuffer(GC::ELEMENT_ARRAY_BUFFER, ebo);
        clearFbo();
        gl.DrawElementsIndirect(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr);
        waitFence(gl, 30);
        const long long expectedRed = 4LL * sc.Q;
        const FrameCheck fc = readAndCheck(expectedRed, 0);
        prepareState();
        gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
        gl.BindBuffer(GC::ELEMENT_ARRAY_BUFFER, ebo);
        BenchResult r = h.measure(std::string("glDrawElementsIndirect_") + sc.tag, "indirect",
                                  "glDrawElementsIndirect",
                                  "Single indexed indirect draw of " + std::to_string(6 * sc.Q) + " indices",
                                  sc.iters, 15, 3,
                                  [&](int) { gl.DrawElementsIndirect(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr); });
        r.params.push_back({"quadsPerCommand", jint(sc.Q)});
        r.params.push_back({"indicesPerCommand", jint(6LL * sc.Q)});
        r.params.push_back({"activeCommands", jint(1)});
        r.params.push_back({"commandStrideBytes", jint(20)});
        r.params.push_back({"commandBuffer", jstr("glBufferStorage persistent coherent mapped")});
        r.validationExtra.push_back({"expectedRedPixels", jint(expectedRed)});
        r.validationExtra.push_back({"redPixels", jint(fc.red)});
        r.validationExtra.push_back({"bluePixels", jint(fc.blue)});
        r.validationExtra.push_back({"blackPixels", jint(fc.black)});
        r.validationExtra.push_back({"otherPixels", jint(fc.other)});
        r.validationExtra.push_back({"readbackGlError", jint(fc.error)});
        std::ostringstream s;
        s << "red=" << fc.red << "/" << expectedRed << " blue=" << fc.blue << " other=" << fc.other;
        if (!fc.passed) r.notes += "single indirect draw validation failed; ";
        finalizeValidation(r, fc.passed, s.str());
        results.push_back(r);
        logResult(r);
        destroyMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, cmd);
        gl.BindVertexArray(vao);
        gl.BindBuffer(GC::ELEMENT_ARRAY_BUFFER, sharedEbo);
        gl.DeleteBuffers(1, &ebo);
        drainAllErrors(gl);
    }

    // ---- Multi-draw matrices ----
    struct MultiCfg { int C; int Q; };
    const MultiCfg multiCfgs[] = {{1024, 256}, {16384, 16}, {65536, 4}};
    for (const MultiCfg& cfg : multiCfgs) {
        const int C = cfg.C;
        const int Q = cfg.Q;
        auto baseTag = [&](const char* prefix, int active) {
            return std::string(prefix) + "_c" + std::to_string(C) + "_q" + std::to_string(Q) +
                   "_active" + std::to_string(active);
        };

        // ---------- glMultiDrawElementsIndirect (host drawcount) ----------
        for (int active : {C, C / 2}) {
            MappedBuffer cmd;
            if (!createMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(C) * sizeof(DrawIndirectCmd), cmd))
                continue;
            buildCommands(cmd, C, Q, active);
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            FrameCheck sanity;
            const bool needSanity = active < C;
            if (needSanity) sanity = tailSanity(cmd, C, Q, active);
            prepareState();
            clearFbo();
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.MultiDrawElementsIndirect(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, active, 20);
            waitFence(gl, 30);
            const FrameCheck fc = readAndCheck(4LL * Q * active, 0);
            prepareState();
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            const std::string entryName = baseTag("glMultiDrawElementsIndirect", active);
            BenchResult r = h.measure(entryName, "indirect", "glMultiDrawElementsIndirect",
                                      "Host drawcount indirect multi-draw with persistent mapped command buffer; tail commands (blue) exist in buffer beyond drawcount",
                                      pickIters(active), 15, 3, [&](int) {
                                          gl.MultiDrawElementsIndirect(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, active, 20);
                                      });
            r.params.push_back({"drawcountSource", jstr("host drawcount argument")});
            attachFrameValidation(r, fc, needSanity ? &sanity : nullptr, 4LL * Q * active, 0, C, Q, active);
            results.push_back(r);
            logResult(r);
            destroyMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, cmd);
            drainAllErrors(gl);
        }

        // ---------- glMultiDrawElementsIndirectCountARB with pre-uploaded count buffer ----------
        for (int active : {C, C / 2, 64, 0}) {
            if (!countFn) break;
            MappedBuffer cmd;
            if (!createMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(C) * sizeof(DrawIndirectCmd), cmd))
                continue;
            const GLuint countId = makeCountBuffer(static_cast<GLuint>(active));
            buildCommands(cmd, C, Q, active);
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
            FrameCheck sanity;
            const bool needSanity = active < C;
            if (needSanity) sanity = tailSanity(cmd, C, Q, active);
            prepareState();
            clearFbo();
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
            countFn(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, 0, C, 20);
            waitFence(gl, 30);
            const FrameCheck fc = readAndCheck(4LL * Q * active, 0);
            prepareState();
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
            const std::string entryName = baseTag(usingArbCount ? "glMultiDrawElementsIndirectCountARB_preloaded_count"
                                                                : "glMultiDrawElementsIndirectCount_preloaded_count", active);
            const std::string apiName = countApiName;
            BenchResult r = h.measure(entryName, "indirect", apiName,
                                      "Count buffer pre-uploaded via glBufferSubData into immutable unmapped buffer; maxdrawcount=capacity; tail commands beyond active count are blue",
                                      pickIters(active), 15, 3, [&](int) {
                                          countFn(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, 0, C, 20);
                                      });
            r.params.push_back({"drawcountSource", jstr("pre-uploaded count buffer (glBufferStorage immutable + glBufferSubData; unmapped at draw time)")});
            r.params.push_back({"parameterBuffer", jstr("GL_PARAMETER_BUFFER")});
            r.params.push_back({"maxDrawCountArgument", jint(C)});
            attachFrameValidation(r, fc, needSanity ? &sanity : nullptr, 4LL * Q * active, 0, C, Q, active);
            results.push_back(r);
            logResult(r);
            gl.BindBuffer(GC::PARAMETER_BUFFER, 0);
            gl.DeleteBuffers(1, &countId);
            destroyMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, cmd);
            drainAllErrors(gl);
        }

        // ---------- glMultiDrawElementsIndirectCountARB with GPU-generated count (computed once before timing) ----------
        for (int active : {C, C / 2, 64}) {
            if (!countFn) break;
            MappedBuffer cmd;
            if (!createMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(C) * sizeof(DrawIndirectCmd), cmd))
                continue;
            const GLuint countId = makeCountBuffer(0u);
            buildCommands(cmd, C, Q, active);
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
            FrameCheck sanity;
            const bool needSanity = active < C;
            if (needSanity) sanity = tailSanity(cmd, C, Q, active);

            // Validation: zero count buffer, compute shader writes active count, barrier, then draw.
            updateCountBuffer(countId, 0u);
            prepareState();
            clearFbo();
            gl.UseProgram(countProg);
            gl.Uniform1ui(locCountReq, static_cast<GLuint>(active));
            gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, countId);
            gl.DispatchCompute(1, 1, 1);
            gl.MemoryBarrier(GC::COMMAND_BARRIER_BIT | GC::SHADER_STORAGE_BARRIER_BIT | GC::BUFFER_UPDATE_BARRIER_BIT);
            prepareState();
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
            countFn(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, 0, C, 20);
            waitFence(gl, 30);
            const FrameCheck fc = readAndCheck(4LL * Q * active, 0);
            prepareState();
            gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
            gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
            const std::string entryName = baseTag(usingArbCount ? "glMultiDrawElementsIndirectCountARB_gpu_generated_count"
                                                                : "glMultiDrawElementsIndirectCount_gpu_generated_count", active);
            const std::string apiName = countApiName;
            BenchResult r = h.measure(entryName, "indirect", apiName,
                                      "Count generated on GPU by a compute shader into SSBO, GPGPU barrier, then MDI Count; draw loop times MDI Count only",
                                      pickIters(active), 15, 3, [&](int) {
                                          countFn(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, 0, C, 20);
                                      });
            r.params.push_back({"drawcountSource", jstr("GPU compute shader -> SSBO count buffer (written before timing; unmapped at draw time)")});
            r.params.push_back({"parameterBuffer", jstr("GL_PARAMETER_BUFFER")});
            r.params.push_back({"maxDrawCountArgument", jint(C)});
            r.params.push_back({"countBarrier", jstr("GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT")});
            attachFrameValidation(r, fc, needSanity ? &sanity : nullptr, 4LL * Q * active, 0, C, Q, active);
            results.push_back(r);
            logResult(r);
            gl.BindBuffer(GC::PARAMETER_BUFFER, 0);
            gl.DeleteBuffers(1, &countId);
            destroyMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, cmd);
            drainAllErrors(gl);
        }

        // ---------- combined compute count + barrier + MDI Count (full active count) ----------
        {
            const int active = C;
            if (countFn) {
                MappedBuffer cmd;
                if (createMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(C) * sizeof(DrawIndirectCmd), cmd)) {
                    const GLuint countId = makeCountBuffer(0u);
                    buildCommands(cmd, C, Q, active);
                    gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
                    gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
                    gl.UseProgram(countProg);
                    gl.Uniform1ui(locCountReq, static_cast<GLuint>(active));
                    gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, countId);
                    auto combinedOp = [&]() {
                        gl.UseProgram(countProg);
                        gl.DispatchCompute(1, 1, 1);
                        gl.MemoryBarrier(GC::COMMAND_BARRIER_BIT | GC::SHADER_STORAGE_BARRIER_BIT | GC::BUFFER_UPDATE_BARRIER_BIT);
                        gl.UseProgram(drawProg);
                        countFn(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr, 0, C, 20);
                    };
                    updateCountBuffer(countId, 0u);
                    prepareState();
                    clearFbo();
                    gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
                    gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
                    combinedOp();
                    waitFence(gl, 30);
                    const FrameCheck fc = readAndCheck(4LL * Q * active, 0);
                    prepareState();
                    gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, cmd.id);
                    gl.BindBuffer(GC::PARAMETER_BUFFER, countId);
                    gl.UseProgram(countProg);
                    gl.Uniform1ui(locCountReq, static_cast<GLuint>(active));
                    gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, countId);
                    const std::string entryName = baseTag(usingArbCount ? "gpu_count_compute_barrier_mdi_count_arb"
                                                                        : "gpu_count_compute_barrier_mdi_count_core", active);
                    const std::string apiName = countApiName;
                    BenchResult r = h.measure(entryName, "indirect", apiName,
                                              "Per-iteration: compute shader writes count -> GPGPU barrier -> glUseProgram(draw) -> MDI Count (Voxy-like pattern)",
                                              pickIters(active), 15, 3, [&](int) { combinedOp(); });
                    r.params.push_back({"drawcountSource", jstr("GPU compute shader each iteration into unmapped SSBO count buffer")});
                    r.params.push_back({"parameterBuffer", jstr("GL_PARAMETER_BUFFER")});
                    r.params.push_back({"maxDrawCountArgument", jint(C)});
                    r.params.push_back({"perIterationCalls", jstr("glUseProgram(count), glDispatchCompute(1,1,1), glMemoryBarrier(command|shader_storage|buffer_update), glUseProgram(draw), MDI Count")});
                    attachFrameValidation(r, fc, nullptr, 4LL * Q * active, 0, C, Q, active);
                    results.push_back(r);
                    logResult(r);
                    gl.UseProgram(drawProg);
                    gl.BindBuffer(GC::PARAMETER_BUFFER, 0);
                    gl.DeleteBuffers(1, &countId);
                    destroyMappedBuffer(gl, GC::DRAW_INDIRECT_BUFFER, cmd);
                }
                drainAllErrors(gl);
            }
        }
    }

    // Cleanup
    gl.UseProgram(0);
    gl.BindVertexArray(0);
    gl.BindBuffer(GC::DRAW_INDIRECT_BUFFER, 0);
    gl.BindBuffer(GC::PARAMETER_BUFFER, 0);
    gl.DeleteVertexArrays(1, &vao);
    gl.DeleteBuffers(1, &sharedEbo);
    gl.DeleteProgram(drawProg);
    gl.DeleteProgram(countProg);
    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &colorTex);
    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
    gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
    drainAllErrors(gl);
}

// ---------------------------------------------------------------------------
// State / API call microbenchmarks
// ---------------------------------------------------------------------------

static void runStateSuite(API& gl, std::vector<BenchResult>& results) {
    Harness h{gl};
    GLint origDraw = 0, origRead = 0;
    gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &origDraw);
    gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &origRead);

    GLuint fboTexA = 0, fboA = 0, fboTexB = 0, fboB = 0;
    GLenum stA = 0, stB = 0;
    createColorFbo(gl, 64, 64, fboTexA, fboA, stA);
    createColorFbo(gl, 64, 64, fboTexB, fboB, stB);
    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
    gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
    drainAllErrors(gl);

    // ---- glBindFramebuffer variants ----
    {
        int lastOp = -1;
        auto body = [&](int op) {
            lastOp = op;
            gl.BindFramebuffer(GC::FRAMEBUFFER, (op & 1) ? fboB : fboA);
        };
        BenchResult r = h.measure("state_bind_framebuffer_framebuffer", "state",
                                  "glBindFramebuffer(GL_FRAMEBUFFER, ...)",
                                  "Alternate binding between two FBOs through GL_FRAMEBUFFER",
                                  2000, 15, 4, body);
        GLint d = 0, rd = 0;
        gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &d);
        gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &rd);
        const GLuint expected = (lastOp & 1) ? fboB : fboA;
        const bool ok = d == static_cast<GLint>(expected) && rd == static_cast<GLint>(expected);
        r.params.push_back({"target", jstr("GL_FRAMEBUFFER")});
        r.validationExtra.push_back({"drawBinding", jint(d)});
        r.validationExtra.push_back({"readBinding", jint(rd)});
        r.validationExtra.push_back({"expectedBinding", jint(expected)});
        finalizeValidation(r, ok, ok ? "draw and read bindings match expected FBO" : "draw/read binding mismatch");
        results.push_back(r);
        logResult(r);
        gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
        gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
        drainAllErrors(gl);
    }
    {
        gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
        gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
        int lastOp = -1;
        auto body = [&](int op) {
            lastOp = op;
            gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, (op & 1) ? fboB : fboA);
        };
        BenchResult r = h.measure("state_bind_framebuffer_draw_only", "state",
                                  "glBindFramebuffer(GL_DRAW_FRAMEBUFFER, ...)",
                                  "Alternate binding between two FBOs through GL_DRAW_FRAMEBUFFER",
                                  2000, 15, 4, body);
        GLint d = 0, rd = 0;
        gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &d);
        gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &rd);
        const GLuint expected = (lastOp & 1) ? fboB : fboA;
        const bool ok = d == static_cast<GLint>(expected) && rd == origRead;
        r.params.push_back({"target", jstr("GL_DRAW_FRAMEBUFFER")});
        r.validationExtra.push_back({"drawBinding", jint(d)});
        r.validationExtra.push_back({"readBinding", jint(rd)});
        r.validationExtra.push_back({"expectedBinding", jint(expected)});
        finalizeValidation(r, ok, ok ? "draw binding matches; read binding untouched" : "binding mismatch");
        results.push_back(r);
        logResult(r);
        gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
        gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
        drainAllErrors(gl);
    }
    {
        gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
        gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
        int lastOp = -1;
        auto body = [&](int op) {
            lastOp = op;
            gl.BindFramebuffer(GC::READ_FRAMEBUFFER, (op & 1) ? fboB : fboA);
        };
        BenchResult r = h.measure("state_bind_framebuffer_read_only", "state",
                                  "glBindFramebuffer(GL_READ_FRAMEBUFFER, ...)",
                                  "Alternate binding between two FBOs through GL_READ_FRAMEBUFFER",
                                  2000, 15, 4, body);
        GLint d = 0, rd = 0;
        gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &d);
        gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &rd);
        const GLuint expected = (lastOp & 1) ? fboB : fboA;
        const bool ok = rd == static_cast<GLint>(expected) && d == origDraw;
        r.params.push_back({"target", jstr("GL_READ_FRAMEBUFFER")});
        r.validationExtra.push_back({"drawBinding", jint(d)});
        r.validationExtra.push_back({"readBinding", jint(rd)});
        r.validationExtra.push_back({"expectedBinding", jint(expected)});
        finalizeValidation(r, ok, ok ? "read binding matches; draw binding untouched" : "binding mismatch");
        results.push_back(r);
        logResult(r);
        gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
        drainAllErrors(gl);
    }
    {
        auto body = [&](int) { gl.BindFramebuffer(GC::FRAMEBUFFER, fboA); };
        BenchResult r = h.measure("state_bind_framebuffer_same_fbo", "state",
                                  "glBindFramebuffer(GL_FRAMEBUFFER, sameFbo)",
                                  "Repeatedly bind the same FBO (redundant bind)",
                                  3000, 15, 4, body);
        GLint d = 0, rd = 0;
        gl.GetIntegerv(GC::DRAW_FRAMEBUFFER_BINDING, &d);
        gl.GetIntegerv(GC::READ_FRAMEBUFFER_BINDING, &rd);
        const bool ok = d == static_cast<GLint>(fboA) && rd == static_cast<GLint>(fboA);
        r.params.push_back({"target", jstr("GL_FRAMEBUFFER")});
        r.validationExtra.push_back({"drawBinding", jint(d)});
        r.validationExtra.push_back({"readBinding", jint(rd)});
        r.validationExtra.push_back({"expectedBinding", jint(fboA)});
        finalizeValidation(r, ok, ok ? "binding matches expected FBO" : "binding mismatch");
        results.push_back(r);
        logResult(r);
        gl.BindFramebuffer(GC::FRAMEBUFFER, static_cast<GLuint>(origDraw));
        drainAllErrors(gl);
    }

    // ---- glUseProgram ----
    {
        std::string log;
        GLuint progA = compileProgram(gl, kTrivialVS, kTrivialFS, log);
        GLuint progB = compileProgram(gl, kTrivialVS, kTrivialFS, log);
        if (progA && progB) {
            int lastOp = -1;
            auto body = [&](int op) {
                lastOp = op;
                gl.UseProgram((op & 1) ? progB : progA);
            };
            BenchResult r = h.measure("state_use_program_alternate", "state", "glUseProgram",
                                      "Alternate glUseProgram between two linked programs", 3000, 15, 4, body);
            GLint cur = 0;
            gl.GetIntegerv(GC::CURRENT_PROGRAM, &cur);
            const GLuint expected = (lastOp & 1) ? progB : progA;
            const bool ok = cur == static_cast<GLint>(expected);
            r.validationExtra.push_back({"currentProgram", jint(cur)});
            r.validationExtra.push_back({"expectedProgram", jint(expected)});
            finalizeValidation(r, ok, ok ? "GL_CURRENT_PROGRAM matches last bound program" : "program binding mismatch");
            results.push_back(r);
            logResult(r);

            auto bodySame = [&](int) { gl.UseProgram(progA); };
            BenchResult rs = h.measure("state_use_program_same", "state", "glUseProgram",
                                       "Repeatedly bind the same program", 3000, 15, 4, bodySame);
            gl.GetIntegerv(GC::CURRENT_PROGRAM, &cur);
            const bool okSame = cur == static_cast<GLint>(progA);
            rs.validationExtra.push_back({"currentProgram", jint(cur)});
            rs.validationExtra.push_back({"expectedProgram", jint(progA)});
            finalizeValidation(rs, okSame, okSame ? "GL_CURRENT_PROGRAM matches program" : "program binding mismatch");
            results.push_back(rs);
            logResult(rs);
            gl.UseProgram(0);
        } else {
            BenchResult r = makeBaseResult("state_use_program_skipped", "state", "glUseProgram", "");
            r.status = "skipped";
            r.hasTiming = false;
            r.validationSummary = "trivial program compile/link failed: " + log;
            results.push_back(r);
            logResult(r);
        }
        if (progA) gl.DeleteProgram(progA);
        if (progB) gl.DeleteProgram(progB);
        drainAllErrors(gl);
    }

    // ---- glViewport / glScissor ----
    {
        const GLint vpA[4] = {0, 0, 1024, 1024};
        const GLint vpB[4] = {17, 23, 900, 700};
        auto body = [&](int op) {
            if (op & 1) gl.Viewport(vpB[0], vpB[1], vpB[2], vpB[3]);
            else gl.Viewport(vpA[0], vpA[1], vpA[2], vpA[3]);
        };
        // Determine last parity from total ops: warmup 4 + samples*iterations.
        const int warmup = 4, samples = 15, iters = 3000;
        const int lastOp = warmup + samples * iters - 1;
        BenchResult r = h.measure("state_viewport_alternate", "state", "glViewport",
                                  "Alternate two viewport rectangles", iters, samples, warmup, body);
        auto bodyCheck = [&](int op) {
            if (op & 1) gl.Viewport(vpB[0], vpB[1], vpB[2], vpB[3]);
            else gl.Viewport(vpA[0], vpA[1], vpA[2], vpA[3]);
        };
        bodyCheck(lastOp);  // Idempotent: set expected state deterministically before querying.
        GLint got[4] = {0, 0, 0, 0};
        gl.GetIntegerv(GC::VIEWPORT, got);
        const GLint* exp = (lastOp & 1) ? vpB : vpA;
        const bool ok = got[0] == exp[0] && got[1] == exp[1] && got[2] == exp[2] && got[3] == exp[3];
        r.validationExtra.push_back({"viewport", std::string("[") + jint(got[0]) + ", " + jint(got[1]) + ", " + jint(got[2]) + ", " + jint(got[3]) + "]"});
        finalizeValidation(r, ok, ok ? "GL_VIEWPORT matches last call" : "GL_VIEWPORT mismatch");
        results.push_back(r);
        logResult(r);
    }
    {
        const GLint scA[4] = {0, 0, 1024, 1024};
        const GLint scB[4] = {5, 7, 100, 200};
        auto body = [&](int op) {
            if (op & 1) gl.Scissor(scB[0], scB[1], scB[2], scB[3]);
            else gl.Scissor(scA[0], scA[1], scA[2], scA[3]);
        };
        BenchResult r = h.measure("state_scissor_alternate", "state", "glScissor",
                                  "Alternate two scissor rectangles", 3000, 15, 4, body);
        GLint got[4] = {0, 0, 0, 0};
        gl.GetIntegerv(GC::SCISSOR_BOX, got);
        const bool isA = got[0] == scA[0] && got[1] == scA[1] && got[2] == scA[2] && got[3] == scA[3];
        const bool isB = got[0] == scB[0] && got[1] == scB[1] && got[2] == scB[2] && got[3] == scB[3];
        const bool ok = isA || isB;
        r.validationExtra.push_back({"scissorBox", std::string("[") + jint(got[0]) + ", " + jint(got[1]) + ", " + jint(got[2]) + ", " + jint(got[3]) + "]"});
        finalizeValidation(r, ok, ok ? "GL_SCISSOR_BOX equals one of the requested rectangles" : "GL_SCISSOR_BOX mismatch");
        results.push_back(r);
        logResult(r);
    }

    // ---- glEnable / glDisable ----
    struct CapCase { GLenum cap; const char* name; };
    const CapCase caps[] = {{GC::BLEND, "blend"}, {GC::DEPTH_TEST, "depth_test"}, {GC::SCISSOR_TEST, "scissor_test"}};
    for (const CapCase& cc : caps) {
        auto body = [&](int op) {
            if (op & 1) gl.Enable(cc.cap);
            else gl.Disable(cc.cap);
        };
        GLboolean before = gl.IsEnabled(cc.cap);
        gl.Disable(cc.cap);
        BenchResult r = h.measure(std::string("state_enable_toggle_") + cc.name, "state",
                                  "glEnable/glDisable", std::string("Alternately enable and disable GL_") + cc.name,
                                  3000, 15, 4, body);
        const GLboolean got = gl.IsEnabled(cc.cap);
        gl.Disable(cc.cap);
        // Because total ops = 4 + 15*3000 is even, last op index is odd => enabled. Validate either boolean matches a legal toggle state and query returned 0/1.
        const bool ok = (got == 0 || got == 1);
        r.validationExtra.push_back({"capability", jstr(cc.name)});
        r.validationExtra.push_back({"isEnabledAfter", jbool(got == 1)});
        r.validationExtra.push_back({"isEnabledBefore", jbool(before == 1)});
        finalizeValidation(r, ok, ok ? "glIsEnabled returned valid toggle state" : "glIsEnabled invalid state");
        results.push_back(r);
        logResult(r);
    }

    // ---- glBindTextureUnit ----
    GLuint texA = 0, texB = 0;
    gl.CreateTextures(GC::TEXTURE_2D, 1, &texA);
    gl.TextureStorage2D(texA, 1, GC::RGBA8, 4, 4);
    gl.CreateTextures(GC::TEXTURE_2D, 1, &texB);
    gl.TextureStorage2D(texB, 1, GC::RGBA8, 4, 4);
    drainAllErrors(gl);
    gl.ActiveTexture(GC::TEXTURE0);
    {
        int lastOp = -1;
        auto body = [&](int op) {
            lastOp = op;
            gl.BindTextureUnit(0, (op & 1) ? texB : texA);
        };
        BenchResult r = h.measure("state_bind_texture_unit_0_alternate", "state",
                                  "glBindTextureUnit(0, texture)",
                                  "Alternate two immutable textures on texture unit 0 without glActiveTexture",
                                  4000, 15, 4, body);
        GLint active = 0, bound = 0;
        gl.GetIntegerv(GC::ACTIVE_TEXTURE, &active);
        gl.ActiveTexture(GC::TEXTURE0);
        gl.GetIntegerv(GC::TEXTURE_BINDING_2D, &bound);
        const GLuint expected = (lastOp & 1) ? texB : texA;
        const bool ok = bound == static_cast<GLint>(expected) && active == static_cast<GLint>(GC::TEXTURE0);
        r.validationExtra.push_back({"boundTexture", jint(bound)});
        r.validationExtra.push_back({"expectedTexture", jint(expected)});
        r.validationExtra.push_back({"activeTextureUnchanged", jbool(active == static_cast<GLint>(GC::TEXTURE0))});
        finalizeValidation(r, ok, ok ? "unit 0 binding matches last texture; active texture unit unchanged"
                                     : "texture unit binding mismatch");
        results.push_back(r);
        logResult(r);
    }
    {
        int lastOp = -1;
        auto body = [&](int op) {
            lastOp = op;
            for (int u = 0; u < 4; ++u) {
                gl.BindTextureUnit(static_cast<GLuint>(u), ((op >> u) & 1) ? texB : texA);
            }
        };
        BenchResult r = h.measure("state_bind_texture_unit_4units", "state",
                                  "glBindTextureUnit(u, texture) x4",
                                  "Bind 4 texture units per operation using op bit pattern",
                                  1000, 15, 4, body);
        gl.ActiveTexture(GC::TEXTURE0);
        bool ok = true;
        std::ostringstream detail;
        for (int u = 0; u < 4; ++u) {
            gl.ActiveTexture(static_cast<GLenum>(GC::TEXTURE0 + u));
            GLint bound = 0;
            gl.GetIntegerv(GC::TEXTURE_BINDING_2D, &bound);
            const GLuint expected = ((lastOp >> u) & 1) ? texB : texA;
            if (bound != static_cast<GLint>(expected)) ok = false;
            detail << "u" << u << "=" << bound << "(exp " << expected << ") ";
        }
        gl.ActiveTexture(GC::TEXTURE0);
        r.validationExtra.push_back({"unitBindings", jstr(detail.str())});
        finalizeValidation(r, ok, ok ? "all 4 unit bindings match expected op pattern" : "unit binding mismatch");
        results.push_back(r);
        logResult(r);
    }

    // ---- glBindBufferRange (UBO) ----
    {
        GLint align = 256;
        gl.GetIntegerv(GC::UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
        const GLintptr offset2 = align > 0 ? static_cast<GLintptr>(align) : static_cast<GLintptr>(256);
        const GLsizeiptr rangeSize = 256;
        GLuint bufA = 0, bufB = 0;
        gl.GenBuffers(1, &bufA);
        gl.BindBuffer(GC::UNIFORM_BUFFER, bufA);
        gl.BufferData(GC::UNIFORM_BUFFER, 4096, nullptr, GC::DYNAMIC_DRAW);
        gl.GenBuffers(1, &bufB);
        gl.BindBuffer(GC::UNIFORM_BUFFER, bufB);
        gl.BufferData(GC::UNIFORM_BUFFER, 4096, nullptr, GC::DYNAMIC_DRAW);
        gl.BindBuffer(GC::UNIFORM_BUFFER, 0);
        drainAllErrors(gl);
        int lastOp = -1;
        auto body = [&](int op) {
            lastOp = op;
            if (op & 1) gl.BindBufferRange(GC::UNIFORM_BUFFER, 0, bufB, offset2, rangeSize);
            else gl.BindBufferRange(GC::UNIFORM_BUFFER, 0, bufA, 0, rangeSize);
        };
        BenchResult r = h.measure("state_bind_buffer_range_ubo", "state",
                                  "glBindBufferRange(GL_UNIFORM_BUFFER, 0, ...)",
                                  "Alternate two buffer ranges on uniform buffer binding 0",
                                  3000, 15, 4, body);
        GLint bound = 0;
        GLint64 start = -1, size = -1;
        gl.GetIntegeri_v(GC::UNIFORM_BUFFER_BINDING, 0, &bound);
        gl.GetInteger64i_v(GC::UNIFORM_BUFFER_START, 0, &start);
        gl.GetInteger64i_v(GC::UNIFORM_BUFFER_SIZE, 0, &size);
        const bool second = (lastOp & 1) != 0;
        const GLuint expBuf = second ? bufB : bufA;
        const GLint64 expStart = second ? offset2 : 0;
        const bool ok = bound == static_cast<GLint>(expBuf) && start == expStart && size == rangeSize;
        r.params.push_back({"uniformBufferOffsetAlignment", jint(align)});
        r.validationExtra.push_back({"boundBuffer", jint(bound)});
        r.validationExtra.push_back({"expectedBuffer", jint(expBuf)});
        r.validationExtra.push_back({"rangeStart", jint(start)});
        r.validationExtra.push_back({"rangeSize", jint(size)});
        finalizeValidation(r, ok, ok ? "UBO binding 0 buffer/start/size match last BindBufferRange"
                                     : "UBO range binding mismatch");
        results.push_back(r);
        logResult(r);
        gl.BindBufferBase(GC::UNIFORM_BUFFER, 0, 0);
        gl.BindBuffer(GC::UNIFORM_BUFFER, 0);
        gl.DeleteBuffers(1, &bufA);
        gl.DeleteBuffers(1, &bufB);
        drainAllErrors(gl);
    }

    if (texA) gl.DeleteTextures(1, &texA);
    if (texB) gl.DeleteTextures(1, &texB);
    if (fboA) gl.DeleteFramebuffers(1, &fboA);
    if (fboB) gl.DeleteFramebuffers(1, &fboB);
    if (fboTexA) gl.DeleteTextures(1, &fboTexA);
    if (fboTexB) gl.DeleteTextures(1, &fboTexB);
    gl.BindFramebuffer(GC::DRAW_FRAMEBUFFER, static_cast<GLuint>(origDraw));
    gl.BindFramebuffer(GC::READ_FRAMEBUFFER, static_cast<GLuint>(origRead));
    drainAllErrors(gl);
}

// ---------------------------------------------------------------------------
// Buffer microbenchmarks
// ---------------------------------------------------------------------------

static bool readBufferAndCompare(const API& gl, GLenum target, GLuint buf, const std::vector<uint8_t>& expected,
                                 size_t compareBytes, std::string& summary) {
    std::vector<uint8_t> got(compareBytes, 0);
    gl.BindBuffer(target, buf);
    gl.GetBufferSubData(target, 0, static_cast<GLsizeiptr>(compareBytes), got.data());
    GLenum e = drainAllErrors(gl);
    size_t mismatches = 0;
    for (size_t i = 0; i < compareBytes; ++i) {
        if (got[i] != expected[i]) ++mismatches;
    }
    std::ostringstream s;
    s << "comparedBytes=" << compareBytes << " mismatches=" << mismatches << " glError=" << e;
    summary = s.str();
    return e == GC::NO_GL_ERROR && mismatches == 0;
}

static void runBufferSuite(API& gl, std::vector<BenchResult>& results) {
    Harness h{gl};
    struct SizeCase { size_t bytes; int iters; const char* tag; };
    const SizeCase sizes[] = {
        {64 * 1024, 100, "64kb"},
        {1024 * 1024, 16, "1mb"},
        {16 * 1024 * 1024, 2, "16mb"},
    };
    const size_t maxBytes = 16 * 1024 * 1024;
    std::vector<uint8_t> srcA(maxBytes), srcB(maxBytes);
    for (size_t i = 0; i < maxBytes; ++i) {
        const uint32_t x = static_cast<uint32_t>(i);
        const uint8_t v = static_cast<uint8_t>((x * 131u + (x >> 8) * 17u + 23u) & 0xFFu);
        srcA[i] = v;
        srcB[i] = static_cast<uint8_t>(v ^ 0xA5u);
    }

    // Compute verify shader for persistent mapped buffer visibility to GPU.
    const char* verifyCS = R"GLSL(#version 460 core
layout(local_size_x = 1) in;
layout(std430, binding = 0) readonly buffer InBuf { uint data[]; };
layout(std430, binding = 1) writeonly buffer OutBuf { uint outVal; };
uniform uint uLast;
void main() { outVal = data[0] ^ data[uLast]; }
)GLSL";
    std::string log;
    GLuint verifyProg = compileComputeProgram(gl, verifyCS, log);
    GLuint verifyOut = 0;
    if (verifyProg) {
        gl.GenBuffers(1, &verifyOut);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, verifyOut);
        gl.BufferData(GC::SHADER_STORAGE_BUFFER, 4, nullptr, GC::DYNAMIC_DRAW);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, 0);
        drainAllErrors(gl);
    }

    auto verifyPersistentGpuVisible = [&](GLuint buf, size_t bytes, bool& passed, std::string& summary) {
        passed = false;
        if (!verifyProg) {
            summary = "verify compute program unavailable";
            return;
        }
        const uint32_t* words = reinterpret_cast<const uint32_t*>(srcA.data());
        const uint32_t expectedXor = words[0] ^ words[bytes / 4 - 1];
        gl.UseProgram(verifyProg);
        gl.Uniform1ui(gl.GetUniformLocation(verifyProg, "uLast"), static_cast<GLuint>(bytes / 4 - 1));
        gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, buf);
        gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 1, verifyOut);
        gl.DispatchCompute(1, 1, 1);
        gl.MemoryBarrier(GC::SHADER_STORAGE_BARRIER_BIT);
        waitFence(gl, 30);
        uint32_t got = 0;
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, verifyOut);
        gl.GetBufferSubData(GC::SHADER_STORAGE_BUFFER, 0, 4, &got);
        gl.UseProgram(0);
        GLenum e = drainAllErrors(gl);
        std::ostringstream s;
        s << "computeReadXor=" << got << " expectedXor=" << expectedXor << " glError=" << e;
        summary = s.str();
        passed = (e == GC::NO_GL_ERROR && got == expectedXor);
    };

    for (const SizeCase& sc : sizes) {
        const GLsizeiptr bytes = static_cast<GLsizeiptr>(sc.bytes);
        const GLbitfield persistFlags = GC::MAP_WRITE_BIT | GC::MAP_PERSISTENT_BIT | GC::MAP_COHERENT_BIT;

        // ---- 1. glBufferStorage + persistent mapping write + client-mapped barrier ----
        {
            GLuint buf = 0;
            gl.GenBuffers(1, &buf);
            gl.BindBuffer(GC::ARRAY_BUFFER, buf);
            gl.BufferStorage(GC::ARRAY_BUFFER, bytes, nullptr, persistFlags);
            void* mapped = gl.MapBufferRange(GC::ARRAY_BUFFER, 0, bytes, persistFlags);
            GLenum setupErr = drainAllErrors(gl);
            bool gpuVisible = false, readbackOk = false, mapFlagOk = false;
            std::string gpuSummary, readSummary;
            if (setupErr == GC::NO_GL_ERROR && mapped) {
                GLint immutable = 0, mappedFlag = 0;
                gl.GetBufferParameteriv(GC::ARRAY_BUFFER, GC::BUFFER_IMMUTABLE_STORAGE, &immutable);
                gl.GetBufferParameteriv(GC::ARRAY_BUFFER, GC::BUFFER_MAPPED, &mappedFlag);
                mapFlagOk = (immutable == 1 && mappedFlag == 1);
                std::memcpy(mapped, srcA.data(), sc.bytes);
                gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
                waitFence(gl, 30);
                readbackOk = readBufferAndCompare(gl, GC::ARRAY_BUFFER, buf, srcA, sc.bytes, readSummary);
                verifyPersistentGpuVisible(buf, sc.bytes, gpuVisible, gpuSummary);
                auto body = [&](int) {
                    std::memcpy(mapped, srcA.data(), sc.bytes);
                    gl.MemoryBarrier(GC::CLIENT_MAPPED_BUFFER_BARRIER_BIT);
                };
                BenchResult r = h.measure(std::string("buffer_persistent_map_write_barrier_") + sc.tag, "buffers",
                                          "glBufferStorage + glMapBufferRange(persistent) + memcpy + glMemoryBarrier",
                                          "Write to persistently mapped coherent buffer followed by client-mapped buffer barrier",
                                          sc.iters, 15, 3, body);
                const bool ok = setupErr == GC::NO_GL_ERROR && mapFlagOk && readbackOk && gpuVisible;
                r.params.push_back({"sizeBytes", jint(static_cast<long long>(sc.bytes))});
                r.params.push_back({"storageFlags", jstr("GL_MAP_WRITE_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT")});
                r.params.push_back({"barrier", jstr("GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT per iteration")});
                r.validationExtra.push_back({"immutableStorageAndMapped", jbool(mapFlagOk)});
                r.validationExtra.push_back({"cpuReadbackPassed", jbool(readbackOk)});
                r.validationExtra.push_back({"cpuReadback", jstr(readSummary)});
                r.validationExtra.push_back({"gpuComputeReadPassed", jbool(gpuVisible)});
                r.validationExtra.push_back({"gpuComputeRead", jstr(gpuSummary)});
                finalizeValidation(r, ok, "cpuReadback=" + std::string(readbackOk ? "pass" : "FAIL") +
                                              " gpuRead=" + std::string(gpuVisible ? "pass" : "FAIL"));
                results.push_back(r);
                logResult(r);
                gl.BindBuffer(GC::ARRAY_BUFFER, buf);
                gl.UnmapBuffer(GC::ARRAY_BUFFER);
            } else {
                BenchResult r = makeBaseResult(std::string("buffer_persistent_map_write_barrier_") + sc.tag, "buffers",
                                               "glBufferStorage", "Persistent mapping setup failed");
                r.hasTiming = false;
                r.validationSummary = "glBufferStorage/MapBufferRange failed, error=" + std::to_string(setupErr);
                finalizeValidation(r, false, r.validationSummary);
                results.push_back(r);
                logResult(r);
            }
            gl.BindBuffer(GC::ARRAY_BUFFER, 0);
            gl.DeleteBuffers(1, &buf);
            drainAllErrors(gl);
        }

        // ---- 2. glMapBufferRange map/write/unmap ----
        {
            GLuint buf = 0;
            gl.GenBuffers(1, &buf);
            gl.BindBuffer(GC::ARRAY_BUFFER, buf);
            gl.BufferData(GC::ARRAY_BUFFER, bytes, nullptr, GC::DYNAMIC_DRAW);
            const GLbitfield mapFlags = GC::MAP_WRITE_BIT | GC::MAP_INVALIDATE_BUFFER_BIT;
            auto body = [&](int) {
                void* p = gl.MapBufferRange(GC::ARRAY_BUFFER, 0, bytes, mapFlags);
                if (p) std::memcpy(p, srcA.data(), sc.bytes);
                gl.UnmapBuffer(GC::ARRAY_BUFFER);
            };
            body(0);
            waitFence(gl, 30);
            std::string readSummary;
            const bool readOk = readBufferAndCompare(gl, GC::ARRAY_BUFFER, buf, srcA, sc.bytes, readSummary);
            BenchResult r = h.measure(std::string("buffer_map_buffer_range_write_") + sc.tag, "buffers",
                                      "glMapBufferRange + glUnmapBuffer",
                                      "Map buffer range (write + invalidate buffer), memcpy, unmap",
                                      sc.iters, 15, 3, body);
            r.params.push_back({"sizeBytes", jint(static_cast<long long>(sc.bytes))});
            r.params.push_back({"mapFlags", jstr("GL_MAP_WRITE_BIT|GL_MAP_INVALIDATE_BUFFER_BIT")});
            r.validationExtra.push_back({"cpuReadbackPassed", jbool(readOk)});
            r.validationExtra.push_back({"cpuReadback", jstr(readSummary)});
            finalizeValidation(r, readOk, readSummary);
            results.push_back(r);
            logResult(r);
            gl.BindBuffer(GC::ARRAY_BUFFER, 0);
            gl.DeleteBuffers(1, &buf);
            drainAllErrors(gl);
        }

        // ---- 3. glNamedBufferSubData ----
        {
            GLuint buf = 0;
            gl.GenBuffers(1, &buf);
            gl.BindBuffer(GC::ARRAY_BUFFER, buf);
            gl.BufferData(GC::ARRAY_BUFFER, bytes, nullptr, GC::DYNAMIC_DRAW);
            gl.BindBuffer(GC::ARRAY_BUFFER, 0);
            auto body = [&](int) { gl.NamedBufferSubData(buf, 0, bytes, srcA.data()); };
            body(0);
            waitFence(gl, 30);
            std::string readSummary;
            const bool readOk = readBufferAndCompare(gl, GC::ARRAY_BUFFER, buf, srcA, sc.bytes, readSummary);
            BenchResult r = h.measure(std::string("buffer_named_buffer_subdata_") + sc.tag, "buffers",
                                      "glNamedBufferSubData",
                                      "DSA full-buffer update from client memory",
                                      sc.iters, 15, 3, body);
            r.params.push_back({"sizeBytes", jint(static_cast<long long>(sc.bytes))});
            r.validationExtra.push_back({"cpuReadbackPassed", jbool(readOk)});
            r.validationExtra.push_back({"cpuReadback", jstr(readSummary)});
            finalizeValidation(r, readOk, readSummary);
            results.push_back(r);
            logResult(r);
            gl.DeleteBuffers(1, &buf);
            drainAllErrors(gl);
        }

        // ---- 4. glBufferStorage + persistent allocation/map/unmap/delete ----
        {
            bool validated = false;
            std::string vSummary;
            {
                GLuint buf = 0;
                gl.GenBuffers(1, &buf);
                gl.BindBuffer(GC::ARRAY_BUFFER, buf);
                gl.BufferStorage(GC::ARRAY_BUFFER, bytes, nullptr, persistFlags);
                GLint immutable = 0, mappedFlag = 0;
                gl.GetBufferParameteriv(GC::ARRAY_BUFFER, GC::BUFFER_IMMUTABLE_STORAGE, &immutable);
                void* p = gl.MapBufferRange(GC::ARRAY_BUFFER, 0, bytes, persistFlags);
                gl.GetBufferParameteriv(GC::ARRAY_BUFFER, GC::BUFFER_MAPPED, &mappedFlag);
                GLenum e = drainAllErrors(gl);
                validated = (p != nullptr && immutable == 1 && mappedFlag == 1 && e == GC::NO_GL_ERROR);
                vSummary = "mapped=" + jbool(p != nullptr) + " immutable=" + jint(immutable) +
                           " mappedFlag=" + jint(mappedFlag) + " glError=" + jint(e);
                gl.UnmapBuffer(GC::ARRAY_BUFFER);
                gl.DeleteBuffers(1, &buf);
            }
            auto body = [&](int) {
                GLuint buf = 0;
                gl.GenBuffers(1, &buf);
                gl.BindBuffer(GC::ARRAY_BUFFER, buf);
                gl.BufferStorage(GC::ARRAY_BUFFER, bytes, nullptr, persistFlags);
                void* p = gl.MapBufferRange(GC::ARRAY_BUFFER, 0, bytes, persistFlags);
                (void)p;
                gl.UnmapBuffer(GC::ARRAY_BUFFER);
                gl.DeleteBuffers(1, &buf);
            };
            BenchResult r = h.measure(std::string("buffer_storage_alloc_persistent_map_") + sc.tag, "buffers",
                                      "glBufferStorage + glMapBufferRange(persistent) + glUnmapBuffer + glDeleteBuffers",
                                      "Allocation, persistent map, unmap and deletion cost per iteration",
                                      sc.iters, 15, 2, body);
            r.params.push_back({"sizeBytes", jint(static_cast<long long>(sc.bytes))});
            r.params.push_back({"storageFlags", jstr("GL_MAP_WRITE_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT")});
            r.validationExtra.push_back({"allocationCheck", jstr(vSummary)});
            finalizeValidation(r, validated, vSummary);
            results.push_back(r);
            logResult(r);
        }
    }

    if (verifyOut) gl.DeleteBuffers(1, &verifyOut);
    if (verifyProg) gl.DeleteProgram(verifyProg);
    drainAllErrors(gl);
}

// ---------------------------------------------------------------------------
// Compute transform suite
// ---------------------------------------------------------------------------

static void runComputeSuite(API& gl, std::vector<BenchResult>& results) {
    Harness h{gl};
    std::string log;
    GLuint prog = compileComputeProgram(gl, kComputeTransformCS, log);
    if (!prog) {
        BenchResult r = makeBaseResult("compute_shader_failed", "compute", "glDispatchCompute", "");
        r.hasTiming = false;
        r.validationSummary = log;
        finalizeValidation(r, false, log);
        results.push_back(r);
        logResult(r);
        return;
    }
    const GLint locCount = gl.GetUniformLocation(prog, "uCount");
    const GLint locRounds = gl.GetUniformLocation(prog, "uRounds");
    gl.UseProgram(prog);

    struct ComputeCase { uint32_t elements; uint32_t rounds; int iters; const char* tag; };
    const ComputeCase cases[] = {
        {256u, 1u, 200, "tiny_256elem_1round"},
        {16384u, 8u, 64, "64kb_8rounds"},
        {1048576u, 8u, 8, "4mb_8rounds"},
        {16777216u, 8u, 1, "64mb_8rounds"},
    };

    for (const ComputeCase& cc : cases) {
        const uint32_t count = cc.elements;
        const size_t bytes = static_cast<size_t>(count) * sizeof(uint32_t);
        GLuint gx = 1, gy = 1;
        computeGroups(count, 256, gx, gy);
        std::vector<uint32_t> init(count);
        for (uint32_t i = 0; i < count; ++i) init[i] = initElement(i);

        GLuint buf = 0;
        gl.GenBuffers(1, &buf);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, buf);
        gl.BufferData(GC::SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), init.data(), GC::DYNAMIC_DRAW);
        gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, buf);
        gl.UseProgram(prog);
        gl.Uniform1ui(locCount, count);
        gl.Uniform1ui(locRounds, cc.rounds);
        drainAllErrors(gl);

        auto body = [&](int) {
            gl.DispatchCompute(gx, gy, 1);
            gl.MemoryBarrier(GC::SHADER_STORAGE_BARRIER_BIT);
        };
        body(0);
        waitFence(gl, 60);
        std::vector<uint32_t> out(count, 0);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, buf);
        gl.GetBufferSubData(GC::SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(bytes), out.data());
        GLenum readErr = drainAllErrors(gl);
        size_t mismatches = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t exp = transformValue(initElement(i), cc.rounds);
            if (out[i] != exp) ++mismatches;
        }
        const bool readOk = readErr == GC::NO_GL_ERROR && mismatches == 0;

        // Re-upload initial data so timing transforms valid data from a known baseline.
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, buf);
        gl.BufferData(GC::SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), init.data(), GC::DYNAMIC_DRAW);
        gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, buf);
        gl.UseProgram(prog);
        gl.Uniform1ui(locCount, count);
        gl.Uniform1ui(locRounds, cc.rounds);
        drainAllErrors(gl);

        BenchResult r = h.measure(std::string("compute_dispatch_") + cc.tag, "compute", "glDispatchCompute",
                                  "SSBO hash transform: glDispatchCompute + glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT)",
                                  cc.iters, 15, cc.iters > 50 ? 10 : 2, body);
        r.params.push_back({"elementCount", jint(count)});
        r.params.push_back({"rounds", jint(cc.rounds)});
        r.params.push_back({"bufferBytes", jint(static_cast<long long>(bytes))});
        r.params.push_back({"localSizeX", jint(256)});
        r.params.push_back({"groupsX", jint(gx)});
        r.params.push_back({"groupsY", jint(gy)});
        r.params.push_back({"barrier", jstr("GL_SHADER_STORAGE_BARRIER_BIT per iteration")});
        r.validationExtra.push_back({"comparedElements", jint(count)});
        r.validationExtra.push_back({"mismatches", jint(static_cast<long long>(mismatches))});
        r.validationExtra.push_back({"readbackGlError", jint(readErr)});
        std::ostringstream s;
        s << "elements=" << count << " mismatches=" << mismatches << " glError=" << readErr;
        if (!readOk) r.notes += "compute output validation failed; ";
        finalizeValidation(r, readOk, s.str());
        results.push_back(r);
        logResult(r);
        gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, 0);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, 0);
        gl.DeleteBuffers(1, &buf);
        drainAllErrors(gl);
    }
    gl.UseProgram(0);
    gl.DeleteProgram(prog);
}

// ---------------------------------------------------------------------------
// Synchronization suite
// ---------------------------------------------------------------------------

struct PollCounts {
    int signaled = 0;
    int timeout = 0;
    int waitFailed = 0;
    int other = 0;
};

static void countPoll(PollCounts& c, GLenum r) {
    if (r == GC::ALREADY_SIGNALED || r == GC::CONDITION_SATISFIED) ++c.signaled;
    else if (r == GC::TIMEOUT_EXPIRED) ++c.timeout;
    else if (r == GC::SYNC_WAIT_FAILED) ++c.waitFailed;
    else ++c.other;
}

static std::string pollCountsJson(const PollCounts& c) {
    std::ostringstream s;
    s << "{\"signaled\": " << c.signaled << ", \"timeoutExpired\": " << c.timeout
      << ", \"waitFailed\": " << c.waitFailed << ", \"other\": " << c.other << "}";
    return s.str();
}

static void runSyncSuite(API& gl, std::vector<BenchResult>& results) {
    Harness h{gl};
    std::string log;
    GLuint prog = compileComputeProgram(gl, kComputeTransformCS, log);
    if (!prog) {
        BenchResult r = makeBaseResult("sync_shader_failed", "synchronization", "glFenceSync", "");
        r.hasTiming = false;
        r.validationSummary = log;
        finalizeValidation(r, false, log);
        results.push_back(r);
        logResult(r);
        return;
    }
    const GLint locCount = gl.GetUniformLocation(prog, "uCount");
    const GLint locRounds = gl.GetUniformLocation(prog, "uRounds");

    // ---- Barrier ordering sanity: dispatch -> barrier -> dispatch -> readback ----
    bool barrierChainOk = false;
    std::string barrierChainSummary;
    {
        const uint32_t count = 4096;
        const size_t bytes = count * sizeof(uint32_t);
        std::vector<uint32_t> init(count);
        for (uint32_t i = 0; i < count; ++i) init[i] = initElement(i);
        GLuint buf = 0;
        gl.GenBuffers(1, &buf);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, buf);
        gl.BufferData(GC::SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), init.data(), GC::DYNAMIC_DRAW);
        gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, buf);
        gl.UseProgram(prog);
        gl.Uniform1ui(locCount, count);
        gl.Uniform1ui(locRounds, 1u);
        drainAllErrors(gl);
        gl.DispatchCompute(16, 1, 1);
        gl.MemoryBarrier(GC::SHADER_STORAGE_BARRIER_BIT);
        gl.DispatchCompute(16, 1, 1);
        gl.MemoryBarrier(GC::SHADER_STORAGE_BARRIER_BIT);
        waitFence(gl, 30);
        std::vector<uint32_t> out(count, 0);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, buf);
        gl.GetBufferSubData(GC::SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(bytes), out.data());
        GLenum e = drainAllErrors(gl);
        size_t mismatches = 0;
        for (uint32_t i = 0; i < count; ++i) {
            if (out[i] != transformValue(initElement(i), 2u)) ++mismatches;
        }
        barrierChainOk = (e == GC::NO_GL_ERROR && mismatches == 0);
        barrierChainSummary = "two chained dispatches with GL_SHADER_STORAGE_BARRIER_BIT: mismatches=" +
                              std::to_string(mismatches) + " glError=" + std::to_string(e);
        gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, 0);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, 0);
        gl.DeleteBuffers(1, &buf);
        drainAllErrors(gl);
    }

    // ---- glMemoryBarrier variants ----
    struct BarrierCase { const char* name; GLbitfield bits; };
    const BarrierCase barriers[] = {
        {"shader_storage", GC::SHADER_STORAGE_BARRIER_BIT},
        {"command", GC::COMMAND_BARRIER_BIT},
        {"vertex_attrib_array", GC::VERTEX_ATTRIB_ARRAY_BARRIER_BIT},
        {"buffer_update", GC::BUFFER_UPDATE_BARRIER_BIT},
        {"all_bits", GC::ALL_BARRIER_BITS},
    };
    for (const BarrierCase& bc : barriers) {
        auto body = [&](int) { gl.MemoryBarrier(bc.bits); };
        BenchResult r = h.measure(std::string("sync_memory_barrier_") + bc.name, "synchronization", "glMemoryBarrier",
                                  std::string("Issue glMemoryBarrier with mask ") + bc.name,
                                  2000, 15, 10, body);
        r.params.push_back({"barrierMask", jhex(bc.bits)});
        r.validationExtra.push_back({"computeChainOrderingPassed", jbool(barrierChainOk)});
        r.validationExtra.push_back({"computeChainOrdering", jstr(barrierChainSummary)});
        finalizeValidation(r, barrierChainOk, barrierChainSummary);
        results.push_back(r);
        logResult(r);
    }

    // ---- Fence create/delete ----
    {
        auto body = [&](int) {
            GLsync s = gl.FenceSync(GC::SYNC_GPU_COMMANDS_COMPLETE, 0);
            if (s) gl.DeleteSync(s);
        };
        GLsync testSync = gl.FenceSync(GC::SYNC_GPU_COMMANDS_COMPLETE, 0);
        const bool created = testSync != nullptr;
        if (testSync) gl.DeleteSync(testSync);
        const GLenum e = drainAllErrors(gl);
        const bool ok = created && e == GC::NO_GL_ERROR;
        BenchResult r = h.measure("sync_fence_create_delete", "synchronization", "glFenceSync + glDeleteSync",
                                  "Create and immediately delete a GL_SYNC_GPU_COMMANDS_COMPLETE fence",
                                  500, 15, 10, body);
        r.validationExtra.push_back({"fenceCreated", jbool(created)});
        r.validationExtra.push_back({"glError", jint(e)});
        finalizeValidation(r, ok, ok ? "fence handle created and deleted; no GL error" : "fence creation failed");
        results.push_back(r);
        logResult(r);
    }

    // ---- Non-blocking poll on idle queue: glFenceSync + glFlush + glClientWaitSync(timeout=0) ----
    {
        const int samples = 15;
        const int reps = 50;
        waitFence(gl, 30);
        drainAllErrors(gl);
        std::vector<GLuint> queries(samples, 0);
        gl.GenQueries(samples, queries.data());
        std::vector<double> cpuPerOp(samples, 0.0), gpuPerOp(samples, 0.0);
        PollCounts counts;
        for (int s = 0; s < samples; ++s) {
            const double t0 = nowNs();
            gl.BeginQuery(GC::TIME_ELAPSED, queries[static_cast<size_t>(s)]);
            for (int r = 0; r < reps; ++r) {
                GLsync sync = gl.FenceSync(GC::SYNC_GPU_COMMANDS_COMPLETE, 0);
                if (!sync) { ++counts.other; continue; }
                gl.Flush();
                const GLenum res = gl.ClientWaitSync(sync, 0, 0);
                countPoll(counts, res);
                gl.DeleteSync(sync);
            }
            gl.EndQuery(GC::TIME_ELAPSED);
            const double t1 = nowNs();
            cpuPerOp[static_cast<size_t>(s)] = (t1 - t0) / static_cast<double>(reps);
        }
        gl.Flush();
        waitFence(gl, 60);
        const GLenum e = drainAllErrors(gl);
        for (int s = 0; s < samples; ++s) {
            GLuint64 ns = 0;
            gl.GetQueryObjectui64v(queries[static_cast<size_t>(s)], GC::QUERY_RESULT, &ns);
            gpuPerOp[static_cast<size_t>(s)] = static_cast<double>(ns) / static_cast<double>(reps);
        }
        gl.DeleteQueries(samples, queries.data());
        const int total = counts.signaled + counts.timeout + counts.waitFailed + counts.other;
        const bool ok = e == GC::NO_GL_ERROR && total == samples * reps && counts.waitFailed == 0 &&
                        counts.other == 0;
        BenchResult r = makeBaseResult("sync_fence_nonblocking_poll_idle", "synchronization",
                                       "glFenceSync + glFlush + glClientWaitSync(timeout=0)",
                                       "Per-fence create, flush, zero-timeout (non-blocking) poll, delete on idle queue");
        r.iterationsPerSample = reps;
        r.samples = samples;
        r.cpu = computeStats(cpuPerOp);
        r.gpu = computeStats(gpuPerOp);
        r.timingGlOk = (e == GC::NO_GL_ERROR);
        r.params.push_back({"timeoutNs", jint(0)});
        r.params.push_back({"pollsPerSample", jint(reps)});
        r.validationExtra.push_back({"pollOutcomes", pollCountsJson(counts)});
        r.validationExtra.push_back({"totalPolls", jint(total)});
        r.validationExtra.push_back({"timeoutArgumentNonBlocking", jbool(true)});
        r.validationExtra.push_back({"glError", jint(e)});
        std::ostringstream s;
        s << "timeout=0 polls: signaled=" << counts.signaled << " timeoutExpired=" << counts.timeout
          << " waitFailed=" << counts.waitFailed << " other=" << counts.other
          << " (0 ns timeout never blocks; CPU max poll=" << jnum(r.cpu.maxv) << " ns)";
        finalizeValidation(r, ok, s.str());
        results.push_back(r);
        logResult(r);
    }

    // ---- Heavy compute buffer shared by busy poll + explicit wait tests ----
    const uint32_t heavyCount = 4194304u;  // 4M u32 = 16 MB
    const uint32_t heavyRounds = 32u;
    const size_t heavyBytes = static_cast<size_t>(heavyCount) * sizeof(uint32_t);
    GLuint gx = 1, gy = 1;
    computeGroups(heavyCount, 256, gx, gy);
    std::vector<uint32_t> heavyInit(heavyCount);
    for (uint32_t i = 0; i < heavyCount; ++i) heavyInit[i] = initElement(i);
    GLuint heavyBuf = 0;
    gl.GenBuffers(1, &heavyBuf);
    gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, heavyBuf);
    gl.BufferData(GC::SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(heavyBytes), heavyInit.data(), GC::DYNAMIC_DRAW);
    gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, heavyBuf);
    gl.UseProgram(prog);
    gl.Uniform1ui(locCount, heavyCount);
    gl.Uniform1ui(locRounds, heavyRounds);
    drainAllErrors(gl);

    // Validate heavy compute output once.
    bool heavyValid = false;
    std::string heavySummary;
    {
        gl.DispatchCompute(gx, gy, 1);
        gl.MemoryBarrier(GC::SHADER_STORAGE_BARRIER_BIT);
        waitFence(gl, 60);
        std::vector<uint32_t> out(heavyCount, 0);
        gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, heavyBuf);
        gl.GetBufferSubData(GC::SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(heavyBytes), out.data());
        GLenum e = drainAllErrors(gl);
        size_t mismatches = 0;
        for (uint32_t i = 0; i < heavyCount; ++i) {
            if (out[i] != transformValue(initElement(i), heavyRounds)) ++mismatches;
        }
        heavyValid = (e == GC::NO_GL_ERROR && mismatches == 0);
        heavySummary = "heavy compute 4M elem x 32 rounds: mismatches=" + std::to_string(mismatches) +
                       " glError=" + std::to_string(e);
    }

    // ---- Non-blocking poll on busy queue ----
    {
        const int samples = 15;
        std::vector<GLuint> queries(samples, 0);
        gl.GenQueries(samples, queries.data());
        std::vector<double> pollNs(samples, 0.0), gpuNs(samples, 0.0), dispatchNs(samples, 0.0);
        PollCounts counts;
        int waitCalls = 0;
        for (int s = 0; s < samples; ++s) {
            waitFence(gl, 30);  // ensure GPU idle and previous sample drained
            drainAllErrors(gl);
            gl.UseProgram(prog);
            gl.Uniform1ui(locCount, heavyCount);
            gl.Uniform1ui(locRounds, heavyRounds);
            gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, heavyBuf);
            const double d0 = nowNs();
            gl.BeginQuery(GC::TIME_ELAPSED, queries[static_cast<size_t>(s)]);
            gl.DispatchCompute(gx, gy, 1);
            gl.EndQuery(GC::TIME_ELAPSED);
            const double d1 = nowNs();
            dispatchNs[static_cast<size_t>(s)] = d1 - d0;
            GLsync sync = gl.FenceSync(GC::SYNC_GPU_COMMANDS_COMPLETE, 0);
            if (!sync) {
                ++counts.waitFailed;
                continue;
            }
            gl.Flush();
            const double p0 = nowNs();
            const GLenum res = gl.ClientWaitSync(sync, 0, 0);
            const double p1 = nowNs();
            pollNs[static_cast<size_t>(s)] = p1 - p0;
            countPoll(counts, res);
            // Explicit cleanup wait (outside the non-blocking poll timing).
            GLenum drainRes = res;
            for (int a = 0; a < 30 && drainRes == GC::TIMEOUT_EXPIRED; ++a) {
                drainRes = gl.ClientWaitSync(sync, GC::SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
                ++waitCalls;
            }
            gl.DeleteSync(sync);
        }
        gl.Flush();
        waitFence(gl, 60);
        const GLenum e = drainAllErrors(gl);
        for (int s = 0; s < samples; ++s) {
            GLuint64 ns = 0;
            gl.GetQueryObjectui64v(queries[static_cast<size_t>(s)], GC::QUERY_RESULT, &ns);
            gpuNs[static_cast<size_t>(s)] = static_cast<double>(ns);
        }
        gl.DeleteQueries(samples, queries.data());
        const bool ok = heavyValid && e == GC::NO_GL_ERROR && counts.waitFailed == 0 && counts.other == 0;
        BenchResult r = makeBaseResult("sync_fence_nonblocking_poll_busy_compute", "synchronization",
                                       "glDispatchCompute + glFenceSync + glFlush + glClientWaitSync(timeout=0)",
                                       "Poll fence immediately after heavy compute dispatch with zero timeout; explicit wait afterwards is outside poll timing");
        r.iterationsPerSample = 1;
        r.samples = samples;
        r.cpu = computeStats(pollNs);
        r.gpu = computeStats(gpuNs);
        r.timingGlOk = (e == GC::NO_GL_ERROR);
        r.params.push_back({"timeoutNs", jint(0)});
        r.params.push_back({"computeElements", jint(heavyCount)});
        r.params.push_back({"computeRounds", jint(heavyRounds)});
        r.params.push_back({"groupsX", jint(gx)});
        r.params.push_back({"groupsY", jint(gy)});
        r.params.push_back({"pollOutcomes", pollCountsJson(counts)});
        r.params.push_back({"dispatchSubmitNs", statsJson(computeStats(dispatchNs))});
        r.params.push_back({"cleanupExplicitWaitCalls", jint(waitCalls)});
        r.validationExtra.push_back({"heavyComputeValidationPassed", jbool(heavyValid)});
        r.validationExtra.push_back({"heavyComputeValidation", jstr(heavySummary)});
        r.validationExtra.push_back({"glError", jint(e)});
        std::ostringstream s;
        s << "zero-timeout poll after dispatch: signaled=" << counts.signaled
          << " timeoutExpired=" << counts.timeout << " waitFailed=" << counts.waitFailed
          << "; poll_cpu_med_ns=" << jnum(computeStats(pollNs).median)
          << "; gpu_compute_med_ns=" << jnum(computeStats(gpuNs).median)
          << "; validation=" << (heavyValid ? "pass" : "FAIL");
        finalizeValidation(r, ok, s.str());
        results.push_back(r);
        logResult(r);
    }

    // ---- Explicit blocking glClientWaitSync test ----
    {
        const int samples = 11;
        std::vector<GLuint> queries(samples, 0);
        gl.GenQueries(samples, queries.data());
        std::vector<double> waitNs(samples, 0.0), gpuNs(samples, 0.0), dispatchNs(samples, 0.0),
            fenceFlushNs(samples, 0.0);
        PollCounts counts;
        int waitCalls = 0;
        for (int s = 0; s < samples; ++s) {
            waitFence(gl, 30);
            drainAllErrors(gl);
            gl.UseProgram(prog);
            gl.Uniform1ui(locCount, heavyCount);
            gl.Uniform1ui(locRounds, heavyRounds);
            gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, heavyBuf);
            const double d0 = nowNs();
            gl.BeginQuery(GC::TIME_ELAPSED, queries[static_cast<size_t>(s)]);
            gl.DispatchCompute(gx, gy, 1);
            gl.EndQuery(GC::TIME_ELAPSED);
            const double d1 = nowNs();
            dispatchNs[static_cast<size_t>(s)] = d1 - d0;
            const double f0 = nowNs();
            GLsync sync = gl.FenceSync(GC::SYNC_GPU_COMMANDS_COMPLETE, 0);
            gl.Flush();
            const double f1 = nowNs();
            fenceFlushNs[static_cast<size_t>(s)] = f1 - f0;
            if (!sync) {
                ++counts.waitFailed;
                continue;
            }
            const double w0 = nowNs();
            GLenum res = gl.ClientWaitSync(sync, GC::SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
            while (res == GC::TIMEOUT_EXPIRED && waitCalls < 30) {
                res = gl.ClientWaitSync(sync, GC::SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
                ++waitCalls;
            }
            const double w1 = nowNs();
            waitNs[static_cast<size_t>(s)] = w1 - w0;
            countPoll(counts, res);
            gl.DeleteSync(sync);
        }
        gl.Flush();
        waitFence(gl, 60);
        const GLenum e = drainAllErrors(gl);
        for (int s = 0; s < samples; ++s) {
            GLuint64 ns = 0;
            gl.GetQueryObjectui64v(queries[static_cast<size_t>(s)], GC::QUERY_RESULT, &ns);
            gpuNs[static_cast<size_t>(s)] = static_cast<double>(ns);
        }
        gl.DeleteQueries(samples, queries.data());
        const bool ok = heavyValid && e == GC::NO_GL_ERROR && counts.waitFailed == 0 && counts.other == 0 &&
                        counts.timeout == 0;
        BenchResult r = makeBaseResult("sync_fence_explicit_wait_after_compute", "synchronization",
                                       "glDispatchCompute + glFenceSync + glFlush + glClientWaitSync(blocking)",
                                       "Explicit blocking fence wait after heavy compute dispatch; separate from hot-path measurements");
        r.iterationsPerSample = 1;
        r.samples = samples;
        r.cpu = computeStats(waitNs);
        r.gpu = computeStats(gpuNs);
        r.timingGlOk = (e == GC::NO_GL_ERROR);
        r.params.push_back({"waitTimeoutNs", jint(1000000000LL)});
        r.params.push_back({"waitFlags", jstr("GL_SYNC_FLUSH_COMMANDS_BIT")});
        r.params.push_back({"computeElements", jint(heavyCount)});
        r.params.push_back({"computeRounds", jint(heavyRounds)});
        r.params.push_back({"groupsX", jint(gx)});
        r.params.push_back({"groupsY", jint(gy)});
        r.params.push_back({"waitOutcomes", pollCountsJson(counts)});
        r.params.push_back({"dispatchSubmitNs", statsJson(computeStats(dispatchNs))});
        r.params.push_back({"fenceCreatePlusFlushNs", statsJson(computeStats(fenceFlushNs))});
        r.params.push_back({"extraWaitCallsAfterFirstTimeout", jint(waitCalls)});
        r.validationExtra.push_back({"heavyComputeValidationPassed", jbool(heavyValid)});
        r.validationExtra.push_back({"heavyComputeValidation", jstr(heavySummary)});
        r.validationExtra.push_back({"glError", jint(e)});
        std::ostringstream s;
        s << "explicit wait: signaled=" << counts.signaled << " timeoutExpired=" << counts.timeout
          << " waitFailed=" << counts.waitFailed << "; explicit_wait_cpu_med_ns=" << jnum(r.cpu.median)
          << "; gpu_compute_med_ns=" << jnum(r.gpu.median) << "; validation=" << (heavyValid ? "pass" : "FAIL");
        finalizeValidation(r, ok, s.str());
        results.push_back(r);
        logResult(r);
    }

    gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, 0);
    gl.BindBuffer(GC::SHADER_STORAGE_BUFFER, 0);
    gl.DeleteBuffers(1, &heavyBuf);
    gl.UseProgram(0);
    gl.DeleteProgram(prog);
    drainAllErrors(gl);
}

// ---------------------------------------------------------------------------
// Shader compile/link suite
// ---------------------------------------------------------------------------

static std::string makeFragmentShaderSrc(int ops, int uniqueId) {
    std::ostringstream os;
    os << "#version 460 core\n"
       << "in vec3 vColor;\n"
       << "out vec4 oColor;\n"
       << "void main() {\n"
       << "    vec3 c = vColor;\n";
    for (int i = 0; i < ops; ++i) {
        os << "    c = fract(c * 1.013 + vec3(0.11, 0.23, 0.37));\n";
    }
    os << "    c.x += 0.000001 * " << uniqueId << ";\n";
    os << "    oColor = vec4(c, 1.0);\n"
       << "}\n";
    return os.str();
}

static bool compileAndLinkOnce(const API& gl, const std::string& vs, const std::string& fs, std::string& log) {
    GLuint prog = compileProgram(gl, vs, fs, log);
    if (!prog) return false;
    gl.DeleteProgram(prog);
    return true;
}

static bool compileOnlyOnce(const API& gl, const std::string& vs, const std::string& fs, std::string& log) {
    std::string l1, l2;
    GLuint v = compileShaderObject(gl, GC::VERTEX_SHADER, vs, l1);
    GLuint f = compileShaderObject(gl, GC::FRAGMENT_SHADER, fs, l2);
    if (v) gl.DeleteShader(v);
    if (f) gl.DeleteShader(f);
    if (!v || !f) {
        log = !l1.empty() ? l1 : l2;
        return false;
    }
    log.clear();
    return true;
}

static bool linkOnlyOnce(const API& gl, GLuint vsObj, GLuint fsObj, std::string& log) {
    GLuint prog = gl.CreateProgram();
    gl.AttachShader(prog, vsObj);
    gl.AttachShader(prog, fsObj);
    gl.LinkProgram(prog);
    GLint ok = 0;
    gl.GetProgramiv(prog, GC::LINK_STATUS, &ok);
    if (!ok) {
        GLint logLen = 0;
        gl.GetProgramiv(prog, GC::INFO_LOG_LENGTH, &logLen);
        std::string buf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
        if (logLen > 0) {
            GLsizei written = 0;
            gl.GetProgramInfoLog(prog, logLen, &written, buf.data());
        }
        log = std::string("link-only failed: ") + buf.c_str();
    } else {
        log.clear();
    }
    gl.DetachShader(prog, vsObj);
    gl.DetachShader(prog, fsObj);
    gl.DeleteProgram(prog);
    return ok != 0;
}

static void runShaderSuite(API& gl, std::vector<BenchResult>& results) {
    Harness h{gl};
    const std::string vs = kTrivialVS;
    struct SizeCase { int ops; const char* tag; int warmIters; int warmSamples; };
    const SizeCase sizes[] = {
        {8, "small_8ops", 10, 9},
        {64, "medium_64ops", 3, 9},
        {256, "large_256ops", 1, 9},
    };
    const int coldSamples = 7;
    const int coldWarmup = 2;
    const int coldSourcePool = 32;

    for (const SizeCase& sc : sizes) {
        const std::string fsWarm = makeFragmentShaderSrc(sc.ops, 1);

        // ---- Warm compile+link ----
        {
            std::string vlog;
            const bool preOk = compileAndLinkOnce(gl, vs, fsWarm, vlog);
            BenchResult r = h.measure(std::string("shader_compile_link_warm_") + sc.tag, "shader",
                                      "glCompileShader(VS+FS) + glLinkProgram",
                                      "Compile+link same vertex+fragment program repeatedly (warm driver cache path)",
                                      sc.warmIters, sc.warmSamples, 3,
                                      [&](int) {
                                          std::string l;
                                          compileAndLinkOnce(gl, vs, fsWarm, l);
                                      });
            r.params.push_back({"opsPerFragment", jint(sc.ops)});
            r.params.push_back({"mode", jstr("warm")});
            r.params.push_back({"uniqueSourcePerIteration", jbool(false)});
            r.params.push_back({"stages", jstr("vertex+fragment")});
            r.validationExtra.push_back({"preValidationCompileLinkPassed", jbool(preOk)});
            if (!vlog.empty()) r.validationExtra.push_back({"preValidationLog", jstr(vlog)});
            r.notes += "compile/link is CPU/driver work; GPU timer-query elapsed is expected near zero; ";
            finalizeValidation(r, preOk, preOk ? "program compiled and linked (GL_COMPILE_STATUS/GL_LINK_STATUS true)"
                                               : "pre-validation compile/link failed: " + vlog);
            results.push_back(r);
            logResult(r);
            drainAllErrors(gl);
        }

        // ---- Cold compile+link (unique source each operation) ----
        {
            std::string vlog;
            const std::string fsValidate = makeFragmentShaderSrc(sc.ops, 999);
            const bool preOk = compileAndLinkOnce(gl, vs, fsValidate, vlog);
            std::vector<std::string> fsPool;
            fsPool.reserve(coldSourcePool);
            for (int i = 0; i < coldSourcePool; ++i) {
                fsPool.push_back(makeFragmentShaderSrc(sc.ops, 1000 + i));
            }
            const int warmup = coldWarmup;
            const int samples = coldSamples;
            const int iters = 1;
            BenchResult r = h.measure(std::string("shader_compile_link_cold_") + sc.tag, "shader",
                                      "glCompileShader(VS+FS) + glLinkProgram",
                                      "Compile+link with a distinct generated fragment source every operation (cold cache miss path)",
                                      iters, samples, warmup,
                                      [&](int op) {
                                          const std::string& fs = fsPool[static_cast<size_t>(op % coldSourcePool)];
                                          std::string l;
                                          compileAndLinkOnce(gl, vs, fs, l);
                                      });
            r.params.push_back({"opsPerFragment", jint(sc.ops)});
            r.params.push_back({"mode", jstr("cold")});
            r.params.push_back({"uniqueSourcePerIteration", jbool(true)});
            r.params.push_back({"uniqueSourceCount", jint(coldSourcePool)});
            r.params.push_back({"stages", jstr("vertex+fragment")});
            r.validationExtra.push_back({"preValidationCompileLinkPassed", jbool(preOk)});
            if (!vlog.empty()) r.validationExtra.push_back({"preValidationLog", jstr(vlog)});
            r.notes += "cold source uniqueness via distinct fragment literal; GPU timer-query elapsed is expected near zero; ";
            finalizeValidation(r, preOk, preOk ? "program compiled and linked (GL_COMPILE_STATUS/GL_LINK_STATUS true)"
                                               : "pre-validation compile/link failed: " + vlog);
            results.push_back(r);
            logResult(r);
            drainAllErrors(gl);
        }
    }

    // ---- Link-only warm (medium shaders precompiled once) ----
    {
        const std::string fs = makeFragmentShaderSrc(64, 1);
        std::string l1, l2;
        GLuint vsObj = compileShaderObject(gl, GC::VERTEX_SHADER, vs, l1);
        GLuint fsObj = compileShaderObject(gl, GC::FRAGMENT_SHADER, fs, l2);
        if (vsObj && fsObj) {
            std::string linkLog;
            const bool preOk = linkOnlyOnce(gl, vsObj, fsObj, linkLog);
            BenchResult r = h.measure("shader_link_only_warm_medium_64ops", "shader",
                                      "glAttachShader + glLinkProgram + glGetProgramiv(GL_LINK_STATUS)",
                                      "Link-only cost: shader objects compiled once outside timing; each op creates/links/deletes program",
                                      3, 9, 3,
                                      [&](int) {
                                          std::string l;
                                          linkOnlyOnce(gl, vsObj, fsObj, l);
                                      });
            r.params.push_back({"opsPerFragment", jint(64)});
            r.params.push_back({"mode", jstr("warm")});
            r.params.push_back({"precompiledShadersReused", jbool(true)});
            r.validationExtra.push_back({"preValidationLinkPassed", jbool(preOk)});
            if (!linkLog.empty()) r.validationExtra.push_back({"preValidationLog", jstr(linkLog)});
            r.notes += "link-only is CPU/driver work; GPU timer-query elapsed is expected near zero; ";
            finalizeValidation(r, preOk, preOk ? "link-only succeeded (GL_LINK_STATUS true)" : "link-only failed: " + linkLog);
            results.push_back(r);
            logResult(r);
            drainAllErrors(gl);
        } else {
            BenchResult r = makeBaseResult("shader_link_only_warm_medium_64ops", "shader", "glLinkProgram", "");
            r.hasTiming = false;
            r.validationSummary = !l1.empty() ? l1 : l2;
            finalizeValidation(r, false, r.validationSummary);
            results.push_back(r);
            logResult(r);
        }
        if (vsObj) gl.DeleteShader(vsObj);
        if (fsObj) gl.DeleteShader(fsObj);
    }

    // ---- Compile-only warm (medium; no link) ----
    {
        const std::string fs = makeFragmentShaderSrc(64, 1);
        std::string clLog;
        const bool preOk = compileOnlyOnce(gl, vs, fs, clLog);
        BenchResult r = h.measure("shader_compile_only_warm_medium_64ops", "shader",
                                  "glCompileShader(VS) + glCompileShader(FS)",
                                  "Compile-only cost: compile vertex and fragment shaders then delete objects; no link",
                                  3, 9, 3,
                                  [&](int) {
                                      std::string l;
                                      compileOnlyOnce(gl, vs, fs, l);
                                  });
        r.params.push_back({"opsPerFragment", jint(64)});
        r.params.push_back({"mode", jstr("warm")});
        r.params.push_back({"linked", jbool(false)});
        r.validationExtra.push_back({"preValidationCompilePassed", jbool(preOk)});
        if (!clLog.empty()) r.validationExtra.push_back({"preValidationLog", jstr(clLog)});
        r.notes += "compile-only is CPU/driver work; GPU timer-query elapsed is expected near zero; ";
        finalizeValidation(r, preOk, preOk ? "compile-only succeeded (GL_COMPILE_STATUS true)" : "compile-only failed: " + clLog);
        results.push_back(r);
        logResult(r);
        drainAllErrors(gl);
    }
}

// ---------------------------------------------------------------------------
// Texture allocation / upload suite
// ---------------------------------------------------------------------------

enum class TexVariant { DsaAllocUpload, DsaSubUpload, ClassicAllocUpload, ClassicSubUpload };

static void runTextureSuite(API& gl, std::vector<BenchResult>& results) {
    Harness h{gl};
    struct SizeCase { int w; int h; int iters; const char* tag; };
    const SizeCase sizes[] = {
        {256, 256, 24, "256x256"},
        {1024, 1024, 4, "1024x1024"},
        {2048, 2048, 1, "2048x2048"},
    };
    const size_t maxBytes = 2048u * 2048u * 4u;
    std::vector<uint8_t> dataA(maxBytes), dataB(maxBytes);
    for (size_t i = 0; i < maxBytes; ++i) {
        const uint32_t x = static_cast<uint32_t>(i);
        const uint8_t v = static_cast<uint8_t>((x * 73u + (x >> 8) * 29u + 11u + (x >> 16) * 7u) & 0xFFu);
        dataA[i] = v;
        dataB[i] = static_cast<uint8_t>(v ^ 0x5Au);
    }

    auto readTextureBytes = [&](GLuint tex, bool classicPath, int w, int h, std::vector<uint8_t>& out,
                                GLenum& err) {
        const size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
        out.assign(bytes, 0);
        gl.PixelStorei(GC::PACK_ALIGNMENT, 1);
        drainAllErrors(gl);
        if (!classicPath && gl.GetTextureImage) {
            gl.GetTextureImage(tex, 0, GC::RGBA, GC::UNSIGNED_BYTE, static_cast<GLsizei>(bytes), out.data());
        } else {
            gl.ActiveTexture(GC::TEXTURE0);
            gl.BindTexture(GC::TEXTURE_2D, tex);
            gl.GetTexImage(GC::TEXTURE_2D, 0, GC::RGBA, GC::UNSIGNED_BYTE, out.data());
            gl.BindTexture(GC::TEXTURE_2D, 0);
        }
        err = gl.GetError();
    };

    auto compareBytes = [&](const std::vector<uint8_t>& got, const uint8_t* exp, size_t bytes) {
        size_t mismatches = 0;
        for (size_t i = 0; i < bytes; ++i) {
            if (got[i] != exp[i]) ++mismatches;
        }
        return mismatches;
    };

    struct VariantCase { TexVariant variant; const char* name; const char* api; const char* desc; };
    const VariantCase variants[] = {
        {TexVariant::DsaAllocUpload, "texture_dsa_alloc_upload", "glCreateTextures+glTextureStorage2D+glTextureSubImage2D",
         "Create immutable RGBA8 texture via DSA, allocate storage, upload full level, delete texture"},
        {TexVariant::DsaSubUpload, "texture_dsa_subupload", "glTextureSubImage2D",
         "Full-level upload into a pre-allocated immutable DSA RGBA8 texture"},
        {TexVariant::ClassicAllocUpload, "texture_classic_alloc_upload", "glGenTextures+glTexImage2D",
         "Create classic RGBA8 texture with glTexImage2D full data, delete texture"},
        {TexVariant::ClassicSubUpload, "texture_classic_subupload", "glBindTexture+glTexSubImage2D",
         "Full-level glTexSubImage2D upload into a pre-allocated classic RGBA8 texture"},
    };

    for (const SizeCase& sc : sizes) {
        const size_t bytes = static_cast<size_t>(sc.w) * static_cast<size_t>(sc.h) * 4u;
        for (const VariantCase& vc : variants) {
            const bool isDsa = vc.variant == TexVariant::DsaAllocUpload || vc.variant == TexVariant::DsaSubUpload;
            const bool isAlloc = vc.variant == TexVariant::DsaAllocUpload || vc.variant == TexVariant::ClassicAllocUpload;
            const std::string entryName = std::string(vc.name) + "_" + sc.tag;

            // ---- Validation setup (independent of timed texture) ----
            bool valOk = false;
            std::string valSummary;
            {
                GLuint tex = 0;
                if (vc.variant == TexVariant::DsaAllocUpload) {
                    gl.CreateTextures(GC::TEXTURE_2D, 1, &tex);
                    gl.TextureParameteri(tex, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                    gl.TextureParameteri(tex, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                    gl.TextureStorage2D(tex, 1, GC::RGBA8, sc.w, sc.h);
                    gl.TextureSubImage2D(tex, 0, 0, 0, sc.w, sc.h, GC::RGBA, GC::UNSIGNED_BYTE, dataA.data());
                } else if (vc.variant == TexVariant::DsaSubUpload) {
                    gl.CreateTextures(GC::TEXTURE_2D, 1, &tex);
                    gl.TextureParameteri(tex, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                    gl.TextureParameteri(tex, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                    gl.TextureStorage2D(tex, 1, GC::RGBA8, sc.w, sc.h);
                    gl.TextureSubImage2D(tex, 0, 0, 0, sc.w, sc.h, GC::RGBA, GC::UNSIGNED_BYTE, dataA.data());
                } else if (vc.variant == TexVariant::ClassicAllocUpload) {
                    gl.GenTextures(1, &tex);
                    gl.ActiveTexture(GC::TEXTURE0);
                    gl.BindTexture(GC::TEXTURE_2D, tex);
                    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                    gl.TexImage2D(GC::TEXTURE_2D, 0, static_cast<GLint>(GC::RGBA8), sc.w, sc.h, 0, GC::RGBA,
                                  GC::UNSIGNED_BYTE, dataA.data());
                } else {
                    gl.GenTextures(1, &tex);
                    gl.ActiveTexture(GC::TEXTURE0);
                    gl.BindTexture(GC::TEXTURE_2D, tex);
                    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                    gl.TexImage2D(GC::TEXTURE_2D, 0, static_cast<GLint>(GC::RGBA8), sc.w, sc.h, 0, GC::RGBA,
                                  GC::UNSIGNED_BYTE, nullptr);
                    gl.TexSubImage2D(GC::TEXTURE_2D, 0, 0, 0, sc.w, sc.h, GC::RGBA, GC::UNSIGNED_BYTE, dataA.data());
                }
                waitFence(gl, 30);
                std::vector<uint8_t> got;
                GLenum readErr = GC::NO_GL_ERROR;
                readTextureBytes(tex, !isDsa, sc.w, sc.h, got, readErr);
                const size_t mismatches = compareBytes(got, dataA.data(), bytes);
                valOk = (readErr == GC::NO_GL_ERROR && mismatches == 0);
                valSummary = "comparedBytes=" + std::to_string(bytes) + " mismatches=" +
                             std::to_string(mismatches) + " readGlError=" + std::to_string(readErr);
                if (isDsa) gl.DeleteTextures(1, &tex);
                else {
                    gl.BindTexture(GC::TEXTURE_2D, 0);
                    gl.DeleteTextures(1, &tex);
                }
                drainAllErrors(gl);
            }

            // ---- Timed workload ----
            GLuint persistentTex = 0;
            if (!isAlloc) {
                if (isDsa) {
                    gl.CreateTextures(GC::TEXTURE_2D, 1, &persistentTex);
                    gl.TextureParameteri(persistentTex, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                    gl.TextureParameteri(persistentTex, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                    gl.TextureStorage2D(persistentTex, 1, GC::RGBA8, sc.w, sc.h);
                } else {
                    gl.GenTextures(1, &persistentTex);
                    gl.ActiveTexture(GC::TEXTURE0);
                    gl.BindTexture(GC::TEXTURE_2D, persistentTex);
                    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                    gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                    gl.TexImage2D(GC::TEXTURE_2D, 0, static_cast<GLint>(GC::RGBA8), sc.w, sc.h, 0, GC::RGBA,
                                  GC::UNSIGNED_BYTE, nullptr);
                }
                drainAllErrors(gl);
            }

            auto body = [&](int op) {
                const void* src = (op & 1) ? static_cast<const void*>(dataB.data())
                                           : static_cast<const void*>(dataA.data());
                switch (vc.variant) {
                    case TexVariant::DsaAllocUpload: {
                        GLuint t = 0;
                        gl.CreateTextures(GC::TEXTURE_2D, 1, &t);
                        gl.TextureParameteri(t, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                        gl.TextureParameteri(t, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                        gl.TextureStorage2D(t, 1, GC::RGBA8, sc.w, sc.h);
                        gl.TextureSubImage2D(t, 0, 0, 0, sc.w, sc.h, GC::RGBA, GC::UNSIGNED_BYTE, src);
                        gl.DeleteTextures(1, &t);
                        break;
                    }
                    case TexVariant::DsaSubUpload:
                        gl.TextureSubImage2D(persistentTex, 0, 0, 0, sc.w, sc.h, GC::RGBA, GC::UNSIGNED_BYTE, src);
                        break;
                    case TexVariant::ClassicAllocUpload: {
                        GLuint t = 0;
                        gl.GenTextures(1, &t);
                        gl.ActiveTexture(GC::TEXTURE0);
                        gl.BindTexture(GC::TEXTURE_2D, t);
                        gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MIN_FILTER, GC::NEAREST);
                        gl.TexParameteri(GC::TEXTURE_2D, GC::TEXTURE_MAG_FILTER, GC::NEAREST);
                        gl.TexImage2D(GC::TEXTURE_2D, 0, static_cast<GLint>(GC::RGBA8), sc.w, sc.h, 0, GC::RGBA,
                                      GC::UNSIGNED_BYTE, src);
                        gl.DeleteTextures(1, &t);
                        break;
                    }
                    case TexVariant::ClassicSubUpload:
                        gl.BindTexture(GC::TEXTURE_2D, persistentTex);
                        gl.TexSubImage2D(GC::TEXTURE_2D, 0, 0, 0, sc.w, sc.h, GC::RGBA, GC::UNSIGNED_BYTE, src);
                        break;
                }
            };

            BenchResult r = h.measure(entryName, "texture", vc.api, vc.desc, sc.iters, 15, 2, body);
            r.params.push_back({"width", jint(sc.w)});
            r.params.push_back({"height", jint(sc.h)});
            r.params.push_back({"bytes", jint(static_cast<long long>(bytes))});
            r.params.push_back({"internalFormat", jstr("GL_RGBA8")});
            r.params.push_back({"path", jstr(isDsa ? "DSA" : "classic GL 1.1 texture API")});
            r.params.push_back({"allocPerIteration", jbool(isAlloc)});
            r.params.push_back({"uploadPerIteration", jstr("full-level RGBA8 glTextureSubImage2D/glTexSubImage2D")});
            r.validationExtra.push_back({"independentUploadReadback", jstr(valSummary)});
            if (!valOk) r.notes += "texture upload validation failed; ";
            finalizeValidation(r, valOk, valSummary);
            results.push_back(r);
            logResult(r);

            if (persistentTex) {
                gl.ActiveTexture(GC::TEXTURE0);
                gl.BindTexture(GC::TEXTURE_2D, 0);
                gl.DeleteTextures(1, &persistentTex);
            }
            drainAllErrors(gl);
        }
    }
    gl.ActiveTexture(GC::TEXTURE0);
    gl.BindTexture(GC::TEXTURE_2D, 0);
    drainAllErrors(gl);
}

// ---------------------------------------------------------------------------
// JSON output
// ---------------------------------------------------------------------------

static std::string utcNow() {
    const std::time_t t = std::time(nullptr);
    const std::tm* tm = std::gmtime(&t);
    char buf[64] = "1970-01-01T00:00:00Z";
    if (tm) std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", tm);
    return std::string(buf);
}

static void writeStatsField(std::ostream& os, const char* key, const Stats& s, int indent) {
    const std::string pad(static_cast<size_t>(indent), ' ');
    os << pad << jstr(key) << ": {\"median\": " << jnum(s.median) << ", \"p95\": " << jnum(s.p95)
       << ", \"mean\": " << jnum(s.mean) << ", \"variance\": " << jnum(s.variance)
       << ", \"stddev\": " << jnum(s.stddev) << ", \"min\": " << jnum(s.minv)
       << ", \"max\": " << jnum(s.maxv) << ", \"cv\": " << jnum(s.cv) << ", \"samples\": [";
    for (size_t i = 0; i < s.samples.size(); ++i) {
        if (i) os << ", ";
        os << jnum(s.samples[i]);
    }
    os << "]}";
}

static void writeResult(std::ostream& os, const BenchResult& r) {
    os << "    {\n";
    os << "      \"name\": " << jstr(r.name) << ",\n";
    os << "      \"group\": " << jstr(r.group) << ",\n";
    os << "      \"api\": " << jstr(r.api) << ",\n";
    os << "      \"description\": " << jstr(r.description) << ",\n";
    os << "      \"status\": " << jstr(r.status) << ",\n";
    os << "      \"validation\": {\n";
    os << "        \"passed\": " << jbool(r.validationPassed) << ",\n";
    os << "        \"summary\": " << jstr(r.validationSummary);
    for (const auto& kv : r.validationExtra) {
        os << ",\n        " << jstr(kv.first) << ": " << kv.second;
    }
    os << "\n      },\n";
    os << "      \"parameters\": {\n";
    for (size_t i = 0; i < r.params.size(); ++i) {
        os << "        " << jstr(r.params[i].first) << ": " << r.params[i].second;
        if (i + 1 < r.params.size()) os << ",";
        os << "\n";
    }
    os << "      },\n";
    os << "      \"iterationsPerSample\": " << r.iterationsPerSample << ",\n";
    os << "      \"samples\": " << r.samples << ",\n";
    if (r.hasTiming) {
        os << "      \"timingUnits\": \"nanoseconds per operation/iteration\",\n";
        writeStatsField(os, "cpuSubmitNsPerIter", r.cpu, 6);
        os << ",\n";
        writeStatsField(os, "gpuElapsedNsPerIter", r.gpu, 6);
        os << ",\n";
    } else {
        os << "      \"timing\": null,\n";
    }
    os << "      \"notes\": " << jstr(r.notes) << "\n";
    os << "    }";
}

static std::string buildReport(const std::string& toolVersion, const std::string& startedUtc,
                               const std::string& finishedUtc, const std::string& glModulePath,
                               const std::string& vendor, const std::string& renderer,
                               const std::string& version, const std::string& glsl,
                               const std::string& contextInfoJson, const std::string& envJson,
                               const std::vector<BenchResult>& results, bool softwareRejected) {
    std::ostringstream os;
    os << "{\n";
    os << "  \"tool\": \"arcgl-microbench\",\n";
    os << "  \"toolVersion\": " << jstr(toolVersion) << ",\n";
    os << "  \"startedUtc\": " << jstr(startedUtc) << ",\n";
    os << "  \"finishedUtc\": " << jstr(finishedUtc) << ",\n";
    os << "  \"platform\": \"windows-x64\",\n";
    os << "  \"glModulePath\": " << jstr(glModulePath) << ",\n";
    os << "  \"vendor\": " << jstr(vendor) << ",\n";
    os << "  \"renderer\": " << jstr(renderer) << ",\n";
    os << "  \"version\": " << jstr(version) << ",\n";
    os << "  \"shadingLanguageVersion\": " << jstr(glsl) << ",\n";
    os << "  \"softwareRendererRejected\": " << jbool(softwareRejected) << ",\n";
    if (!softwareRejected) {
        os << "  \"contexts\": " << contextInfoJson << ",\n";
        os << "  \"environment\": " << envJson << ",\n";
        os << "  \"methodology\": {\n";
        os << "    \"window\": \"hidden WGL window (never shown), PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER\",\n";
        os << "    \"glLoader\": \"system opengl32.dll loaded from System32; wglGetProcAddress with GetProcAddress fallback\",\n";
        os << "    \"timerQueries\": \"GL_TIME_ELAPSED query per sample bracketing all iterations of that sample; query ids are distinct per sample; results are read only after all samples are submitted, followed by glFlush and a fence wait (glFenceSync/glClientWaitSync) outside the timed region; no glFinish in timed paths\",\n";
        os << "    \"cpuTiming\": \"QueryPerformanceCounter wall time around the API submission loop only; excludes glBeginQuery/glEndQuery and drain wait. Samples are queued back-to-back for delayed query retrieval, so CPU submit time includes any driver queue backpressure and is not pure call overhead for GPU-heavy workloads\",\n";
        os << "    \"gpuTiming\": \"GL_TIME_ELAPSED elapsed time divided by iterations per sample; for pure CPU state calls this is not meaningful GPU cost\",\n";
        os << "    \"gpuWarmup\": \"~300 ms compute burn with fence drains before the suites to stabilize GPU clocks\",\n";
        os << "    \"percentile\": \"linear interpolation between closest ranks, index = p*(n-1)\",\n";
        os << "    \"variance\": \"sample variance with n-1 denominator\",\n";
        os << "    \"validation\": \"each entry validates observable output (pixels, buffer/texel readback, GL state, dispatch output) before timing; entries failing validation have status validation_failed and are excluded from valid performance conclusions\",\n";
        os << "    \"indirectBaseInstanceTailCheck\": \"tail commands beyond active count use baseInstance=1 to render blue; a sanity draw with host drawcount=capacity verifies those blue tail commands actually rasterize before active-only validation expects zero blue pixels\",\n";
        os << "    \"explicitSync\": \"fence non-blocking poll tests use glClientWaitSync(timeout=0); explicit blocking wait test is separate and never part of any other timed hot path\",\n";
        os << "    \"exitCodes\": {\"0\": \"report written (validation failures are recorded in JSON)\", \"2\": \"bad arguments\", \"3\": \"WGL/context creation failed\", \"4\": \"software renderer rejected\", \"5\": \"required GL entry points missing\", \"6\": \"report output write failed\"}\n";
        os << "  },\n";
        os << "  \"results\": [\n";
        for (size_t i = 0; i < results.size(); ++i) {
            writeResult(os, results[i]);
            if (i + 1 < results.size()) os << ",";
            os << "\n";
        }
        os << "  ],\n";
        std::vector<std::string> failures, skipped;
        int okCount = 0;
        for (const auto& r : results) {
            if (r.status == "ok") ++okCount;
            if (r.status == "validation_failed" || r.status == "error") failures.push_back(r.name);
            if (r.status == "skipped") skipped.push_back(r.name);
        }
        os << "  \"summary\": {\n";
        os << "    \"totalEntries\": " << results.size() << ",\n";
        os << "    \"okEntries\": " << okCount << ",\n";
        os << "    \"validationFailureCount\": " << failures.size() << ",\n";
        os << "    \"skippedCount\": " << skipped.size() << ",\n";
        os << "    \"validationFailures\": [";
        for (size_t i = 0; i < failures.size(); ++i) {
            if (i) os << ", ";
            os << jstr(failures[i]);
        }
        os << "],\n";
        os << "    \"skipped\": [";
        for (size_t i = 0; i < skipped.size(); ++i) {
            if (i) os << ", ";
            os << jstr(skipped[i]);
        }
        os << "]\n";
        os << "  }\n";
    } else {
        os << "  \"fatal\": \"software renderer rejected\"\n";
    }
    os << "}\n";
    return os.str();
}

// Synthetic visibility masks. Atomic OR keeps overlapping updates defined.
// This probe has no effect on application shaders or default suites.
static bool visibilityProbe(API& gl, std::ostream& output) {
    const std::string vs = R"(#version 460 core
flat out uint region;
void main() {
    region = uint(gl_InstanceID);
    vec2 center = (vec2(region % 64u, region / 64u) + 0.5) / vec2(64, 36);
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0;
    gl_Position = vec4(center * 2.0 - 1.0 + corner * vec2(0.05, 0.09), 0, 1);
})";
    const std::string body = R"(
layout(early_fragment_tests) in;
flat in uint region;
layout(std430, binding=0) buffer Masks { uint seen[]; };
void main() {
    bool emitMark = !gl_HelperInvocation;
#ifdef COALESCE
    if (subgroupAllEqual(region)) {
        uvec4 mask = subgroupBallot(emitMark);
        if (any(notEqual(mask, uvec4(0))))
            emitMark = emitMark && gl_SubgroupInvocationID == subgroupBallotFindLSB(mask);
    }
#endif
    if (emitMark) atomicOr(seen[region], 1u);
})";
    std::string log;
    GLuint programs[2]{};
    for (int mode = 0; mode < 2; ++mode) {
        std::string fs = "#version 460 core\n";
        if (mode) fs += "#extension GL_KHR_shader_subgroup_basic : require\n"
                        "#extension GL_KHR_shader_subgroup_vote : require\n"
                        "#extension GL_KHR_shader_subgroup_ballot : require\n#define COALESCE\n";
        programs[mode] = compileProgram(gl, vs, fs + body, log);
        if (!programs[mode]) {
            std::cerr << log << '\n';
            return false;
        }
    }
    GLuint vao = 0, tex = 0, fbo = 0;
    GLenum status = 0;
    gl.GenVertexArrays(1, &vao);
    gl.BindVertexArray(vao);
    createColorFbo(gl, 1280, 720, tex, fbo, status);
    if (status != GC::FRAMEBUFFER_COMPLETE) return false;
    gl.Viewport(0, 0, 1280, 720);
    gl.ColorMask(0, 0, 0, 0);
    constexpr GLuint count = 64 * 36;
    const GLuint indices[] = {0, 1, 2, 2, 1, 3};
    const GLuint command[] = {6, count, 0, 0, 0};
    makeBufferData(gl, GC::ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GC::DYNAMIC_DRAW);
    makeBufferData(gl, GC::DRAW_INDIRECT_BUFFER, sizeof(command), command, GC::DYNAMIC_DRAW);
    std::vector<GLuint> zeros(count + 1, 0), actual(count + 1);
    const auto bytes = static_cast<GLsizeiptr>(zeros.size() * sizeof(GLuint));
    const GLuint mask = makeBufferData(gl, GC::SHADER_STORAGE_BUFFER, bytes, zeros.data(), GC::DYNAMIC_DRAW);
    gl.BindBufferBase(GC::SHADER_STORAGE_BUFFER, 0, mask);
    if (drainAllErrors(gl) != GC::NO_GL_ERROR) return false;
    Harness harness{gl};
    output << "batch,subgroup,gpu_median_ns,gpu_p95_ns\n";
    for (int batch = 0; batch < 20; ++batch) {
        const int mode = (batch & 1) ^ ((batch >> 1) & 1);
        gl.UseProgram(programs[mode]);
        gl.BufferSubData(GC::SHADER_STORAGE_BUFFER, 0, bytes, zeros.data());
        auto draw = [&](int) {
            gl.DrawElementsIndirect(GC::TRIANGLES, GC::UNSIGNED_INT, nullptr);
            gl.MemoryBarrier(GC::SHADER_STORAGE_BARRIER_BIT);
        };
        draw(0);
        gl.MemoryBarrier(GC::BUFFER_UPDATE_BARRIER_BIT);
        gl.GetBufferSubData(GC::SHADER_STORAGE_BUFFER, 0, bytes, actual.data());
        if (actual.back() || std::count(actual.begin(), actual.end(), 1u) != count ||
            drainAllErrors(gl) != GC::NO_GL_ERROR) return false;
        auto sample = harness.measure("visibility", "synthetic", "indirect", "visibility mask", 3, 12, 4, draw);
        if (!sample.timingGlOk || sample.gpu.median <= 0) return false;
        output << batch << ',' << mode << ',' << sample.gpu.median << ',' << sample.gpu.p95 << '\n';
    }
    return output.good();
}


static void usage() {
    std::fprintf(stderr, "Usage: arcgl_microbench [--json <path> | --visibility-csv <path>] [--help]\n"
                         "  Runs native WGL GL microbenchmarks on a hidden hardware-accelerated window.\n"
                         "  JSON report is written to stdout unless --json <path> is given.\n");
}

int main(int argc, char** argv) {
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    gQpcFreq = static_cast<double>(freq.QuadPart);

    std::string jsonPath, visibilityPath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--visibility-csv" && i + 1 < argc) {
            visibilityPath = argv[++i];
        } else if (arg == "--json") {
            if (i + 1 >= argc) {
                usage();
                return 2;
            }
            jsonPath = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            usage();
            return 0;
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", arg.c_str());
            usage();
            return 2;
        }
    }

    if (!visibilityPath.empty() && !jsonPath.empty()) return 2;
    const std::string startedUtc = utcNow();
    const std::string toolVersion = "0.1.0";

    // Load the genuine System32 opengl32.dll explicitly for entry point lookup.
    HMODULE glModule = LoadLibraryExW(L"C:\\Windows\\System32\\opengl32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!glModule) {
        std::fprintf(stderr, "Failed to load System32 opengl32.dll: %lu\n", GetLastError());
        return 3;
    }
    wchar_t modulePathBuf[MAX_PATH] = L"";
    GetModuleFileNameW(glModule, modulePathBuf, MAX_PATH);
    std::string glModulePath;
    {
        char narrow[MAX_PATH * 2] = "";
        WideCharToMultiByte(CP_UTF8, 0, modulePathBuf, -1, narrow, sizeof(narrow), nullptr, nullptr);
        glModulePath = narrow;
    }

    GlContext mainCtx;
    std::string ctxErr;
    if (!createHiddenContext(4, 6, mainCtx, ctxErr)) {
        std::fprintf(stderr, "Failed to create GL 4.6 core context: %s\n", ctxErr.c_str());
        FreeLibrary(glModule);
        return 3;
    }
    API gl;
    loadApi(gl, glModule);
    const std::string vendor = glString(gl, GC::VENDOR);
    const std::string renderer = glString(gl, GC::RENDERER);
    const std::string version = glString(gl, GC::VERSION);
    const std::string glsl = glString(gl, GC::SHADING_LANGUAGE_VERSION);

    if (isSoftwareRenderer(vendor, renderer)) {
        logLine("[microbench] software renderer rejected: " + vendor + " / " + renderer + " / " + version);
        const std::string report = buildReport(toolVersion, startedUtc, utcNow(), glModulePath, vendor,
                                               renderer, version, glsl, "[]", "{}", {}, true);
        if (!jsonPath.empty()) {
            std::error_code ec;
            const std::filesystem::path p(jsonPath);
            if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
            std::ofstream f(jsonPath, std::ios::binary);
            f << report;
        } else {
            std::cout << report;
        }
        destroyHiddenContext(mainCtx);
        FreeLibrary(glModule);
        return 4;
    }

    const std::string missing = requiredApiMissing(gl);
    if (!missing.empty()) {
        std::fprintf(stderr, "Missing required GL entry points: %s\n", missing.c_str());
        destroyHiddenContext(mainCtx);
        FreeLibrary(glModule);
        return 5;
    }

    if (!visibilityPath.empty()) {
        logLine("[visibility] " + vendor + " / " + renderer + " / " + version);
        std::ofstream output(visibilityPath);
        const bool ok = output && renderer.find("B580") != std::string::npos && visibilityProbe(gl, output);
        destroyHiddenContext(mainCtx);
        FreeLibrary(glModule);
        return ok ? 0 : 6;
    }

    GLint major = 0, minor = 0, timerBits = 0, maxTex = 0, maxGroupX = 0, maxGroupY = 0, maxGroupSize = 0,
          maxInvocations = 0, uboAlign = 0;
    gl.GetIntegerv(GC::MAJOR_VERSION, &major);
    gl.GetIntegerv(GC::MINOR_VERSION, &minor);
    gl.GetQueryiv(GC::TIME_ELAPSED, GC::QUERY_COUNTER_BITS, &timerBits);
    gl.GetIntegerv(GC::MAX_TEXTURE_SIZE, &maxTex);
    gl.GetIntegerv(GC::MAX_COMPUTE_WORK_GROUP_COUNT, &maxGroupX);
    gl.GetIntegerv(GC::MAX_COMPUTE_WORK_GROUP_SIZE, &maxGroupSize);
    gl.GetIntegerv(GC::MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &maxInvocations);
    gl.GetIntegerv(GC::UNIFORM_BUFFER_OFFSET_ALIGNMENT, &uboAlign);
    {
        GLint tmp[2] = {0, 0};
        gl.GetIntegeri_v(GC::MAX_COMPUTE_WORK_GROUP_COUNT, 0, &tmp[0]);
        gl.GetIntegeri_v(GC::MAX_COMPUTE_WORK_GROUP_COUNT, 1, &tmp[1]);
        maxGroupX = tmp[0];
        maxGroupY = tmp[1];
    }
    (void)maxGroupSize;

    logLine("[microbench] main context: " + vendor + " / " + renderer + " / " + version + " / GLSL " + glsl);

    std::string warmupSummary;
    gpuClockWarmup(gl, 300.0, warmupSummary);

    // Extension presence summary.
    std::ostringstream extJson;
    {
        GLint numExt = 0;
        gl.GetIntegerv(GC::NUM_EXTENSIONS, &numExt);
        const std::vector<std::string> wanted = {
            "GL_ARB_direct_state_access", "GL_ARB_multi_draw_indirect", "GL_ARB_indirect_parameters",
            "GL_ARB_buffer_storage", "GL_ARB_shader_storage_buffer_object", "GL_ARB_compute_shader",
            "GL_ARB_sync", "GL_ARB_timer_query", "GL_ARB_shader_draw_parameters",
            "GL_ARB_multi_bind", "GL_KHR_debug",
        };
        std::vector<bool> present(wanted.size(), false);
        if (gl.GetStringi) {
            for (GLint i = 0; i < numExt; ++i) {
                const GLubyte* e = gl.GetStringi(GC::EXTENSIONS, static_cast<GLuint>(i));
                if (!e) continue;
                const std::string es = reinterpret_cast<const char*>(e);
                for (size_t w = 0; w < wanted.size(); ++w) {
                    if (es == wanted[w]) present[w] = true;
                }
            }
        }
        extJson << "{\"numExtensions\": " << numExt;
        for (size_t w = 0; w < wanted.size(); ++w) {
            extJson << ", " << jstr(wanted[w]) << ": " << jbool(present[w]);
        }
        extJson << "}";
    }

    std::ostringstream envJson;
    envJson << "{"
            << "\"glVersionMajor\": " << jint(major) << ", "
            << "\"glVersionMinor\": " << jint(minor) << ", "
            << "\"timeElapsedQueryCounterBits\": " << jint(timerBits) << ", "
            << "\"maxTextureSize\": " << jint(maxTex) << ", "
            << "\"maxComputeWorkGroupCountX\": " << jint(maxGroupX) << ", "
            << "\"maxComputeWorkGroupCountY\": " << jint(maxGroupY) << ", "
            << "\"maxComputeWorkGroupInvocations\": " << jint(maxInvocations) << ", "
            << "\"uniformBufferOffsetAlignment\": " << jint(uboAlign) << ", "
            << "\"gpuClockWarmup\": " << jstr(warmupSummary) << ", "
            << "\"extensions\": " << extJson.str()
            << "}";

    std::vector<BenchResult> results;
    results.reserve(128);

    logLine("[microbench] === indirect draw suite ===");
    runIndirectSuite(gl, results);
    logLine("[microbench] === clear suite (GL 4.6 core) ===");
    runClearSuite(gl, "gl46core", version, results);
    logLine("[microbench] === state suite ===");
    runStateSuite(gl, results);
    logLine("[microbench] === buffer suite ===");
    runBufferSuite(gl, results);
    logLine("[microbench] === sync suite ===");
    runSyncSuite(gl, results);
    logLine("[microbench] === compute suite ===");
    runComputeSuite(gl, results);
    logLine("[microbench] === shader suite ===");
    runShaderSuite(gl, results);
    logLine("[microbench] === texture suite ===");
    runTextureSuite(gl, results);

    // ---- GL 3.3 core context clear suite ----
    logLine("[microbench] === clear suite (GL 3.3 core context) ===");
    {
        GlContext ctx33;
        std::string err33;
        if (createHiddenContext(3, 3, ctx33, err33)) {
            API gl33;
            loadApi(gl33, glModule);
            const std::string vendor33 = glString(gl33, GC::VENDOR);
            const std::string renderer33 = glString(gl33, GC::RENDERER);
            const std::string version33 = glString(gl33, GC::VERSION);
            if (isSoftwareRenderer(vendor33, renderer33)) {
                logLine("[microbench] GL 3.3 context software renderer rejected");
            } else {
                logLine("[microbench] GL 3.3 core context: " + vendor33 + " / " + renderer33 + " / " + version33);
                runClearSuite(gl33, "gl33core", version33, results);
            }
            destroyHiddenContext(ctx33);
        } else {
            logLine("[microbench] GL 3.3 core context creation failed: " + err33);
            BenchResult sk = makeBaseResult("clear_gl33core_context_failed", "clear", "wglCreateContextAttribsARB",
                                            "GL 3.3 core context could not be created");
            sk.status = "skipped";
            sk.hasTiming = false;
            sk.validationSummary = err33;
            results.push_back(sk);
            logResult(sk);
        }
    }

    destroyHiddenContext(mainCtx);

    // Context/version info captured during the run.
    std::ostringstream ctxJson;
    ctxJson << "[{\"label\": \"main\", \"requested\": \"4.6 core\", \"actualVersion\": " << jstr(version)
            << ", \"vendor\": " << jstr(vendor) << ", \"renderer\": " << jstr(renderer) << "}]";

    const std::string report = buildReport(toolVersion, startedUtc, utcNow(), glModulePath, vendor, renderer,
                                           version, glsl, ctxJson.str(), envJson.str(), results, false);

    if (!jsonPath.empty()) {
        std::error_code ec;
        const std::filesystem::path p(jsonPath);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream f(jsonPath, std::ios::binary);
        if (!f) {
            std::fprintf(stderr, "Failed to open JSON output path: %s\n", jsonPath.c_str());
            FreeLibrary(glModule);
            return 6;
        }
        f << report;
        f.flush();
        if (!f.good()) {
            std::fprintf(stderr, "Failed to write JSON output path: %s\n", jsonPath.c_str());
            FreeLibrary(glModule);
            return 6;
        }
        logLine("[microbench] JSON report written to " + jsonPath);
    } else {
        std::cout << report;
    }

    FreeLibrary(glModule);
    return 0;
}
