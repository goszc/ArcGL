#pragma once

#include <windows.h>

#include "core/config.h"

namespace arcgl {

// Wrapper entry points available to name-based dispatch. Kept as data so unit
// tests can inject distinct fake wrapper pointers without a real GL context.
struct DispatchWrappers {
    PROC shader_source = nullptr;
    PROC clear_named_framebuffer_fv = nullptr;
    PROC clear_named_framebuffer_iv = nullptr;
    PROC clear_named_framebuffer_fi = nullptr;
    PROC multi_draw_count_arb = nullptr;
    PROC multi_draw_count_core = nullptr;
    PROC wgl_create_context = nullptr;
    PROC wgl_delete_context = nullptr;
    PROC wgl_make_current = nullptr;
    PROC wgl_create_context_attribs_arb = nullptr;
    PROC wgl_make_context_current_arb = nullptr;
    PROC wgl_make_context_current_ext = nullptr;
};

struct DispatchSelection {
    PROC proc = nullptr;
    bool wrapped = false;
};

// Chooses either the genuine pointer, a wrapper, or null. `genuine` must be the
// raw system resolver result; sentinel values are normalized to null. Safe mode
// always returns the genuine normalized pointer and never selects a wrapper.
// When a selected wrapper address equals the "genuine" pointer (which would
// recurse if invoked), null is returned instead of publishing a recursive
// wrapper.
DispatchSelection selectDispatchProc(LPCSTR name, PROC genuine, const Config& config,
                                     const DispatchWrappers& wrappers);

}  // namespace arcgl
