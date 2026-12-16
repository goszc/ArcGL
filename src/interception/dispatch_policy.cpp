#include "interception/dispatch_policy.h"

#include <cstring>

#include "core/gl_types.h"

namespace arcgl {
namespace {

bool equalName(LPCSTR name, const char* expected) {
    return name != nullptr && std::strcmp(name, expected) == 0;
}

DispatchSelection choose(LPCSTR name, PROC genuine, const Config& config, const DispatchWrappers& wrappers) {
    if (name == nullptr || name[0] == '\0' || isInvalidProc(genuine)) {
        return {};
    }
    if (config.safe_mode) {
        return {genuine, false};
    }

    auto wrap = [genuine](PROC wrapper) -> DispatchSelection {
        if (wrapper == nullptr) return {genuine, false};
        if (wrapper == genuine) return {};
        return {wrapper, true};
    };

    if (config.experimental && config.raster_election && equalName(name, "glShaderSource")) {
        return wrap(wrappers.shader_source);
    }
    if (equalName(name, "glClearNamedFramebufferfv")) {
        if (config.framebuffer_clear_workaround == TriState::Off) return {genuine, false};
        return wrap(wrappers.clear_named_framebuffer_fv);
    }
    if (equalName(name, "glClearNamedFramebufferiv")) {
        if (config.framebuffer_clear_workaround == TriState::Off) return {genuine, false};
        return wrap(wrappers.clear_named_framebuffer_iv);
    }
    if (equalName(name, "glClearNamedFramebufferfi")) {
        if (config.framebuffer_clear_workaround == TriState::Off) return {genuine, false};
        return wrap(wrappers.clear_named_framebuffer_fi);
    }
    if (equalName(name, "glMultiDrawElementsIndirectCountARB")) {
        if (!config.profiling && !config.indirect_draw_workaround) return {genuine, false};
        return wrap(wrappers.multi_draw_count_arb);
    }
    if (equalName(name, "glMultiDrawElementsIndirectCount")) {
        if (!config.profiling && !config.indirect_draw_workaround) return {genuine, false};
        return wrap(wrappers.multi_draw_count_core);
    }
    // WGL lifecycle observation. Only names we can forward with their exact
    // ABI are wrapped; legacy/unknown names pass through unchanged.
    if (equalName(name, "wglCreateContext")) return wrap(wrappers.wgl_create_context);
    if (equalName(name, "wglDeleteContext")) return wrap(wrappers.wgl_delete_context);
    if (equalName(name, "wglMakeCurrent")) return wrap(wrappers.wgl_make_current);
    if (equalName(name, "wglCreateContextAttribsARB")) return wrap(wrappers.wgl_create_context_attribs_arb);
    if (equalName(name, "wglMakeContextCurrentARB")) return wrap(wrappers.wgl_make_context_current_arb);
    if (equalName(name, "wglMakeContextCurrentEXT")) return wrap(wrappers.wgl_make_context_current_ext);
    return {genuine, false};
}

}  // namespace

DispatchSelection selectDispatchProc(LPCSTR name, PROC genuine, const Config& config,
                                     const DispatchWrappers& wrappers) {
    return choose(name, genuine, config, wrappers);
}

}  // namespace arcgl
