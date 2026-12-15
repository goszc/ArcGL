#pragma once

#include "core/config.h"
#include "core/gl_types.h"
#include "hardware/profile.h"

namespace arcgl {

// Buffer enums for glClearBuffer*/glClearNamedFramebuffer*. Kept local to the
// compatibility layer because core/gl_types.h currently aliases kGlStencil to
// 0x0B90 (GL_STENCIL_TEST) instead of GL_STENCIL (0x1802).
inline constexpr GLenum kClearBufferDepth = 0x1801;
inline constexpr GLenum kClearBufferStencil = 0x1802;
inline constexpr GLenum kClearBufferDepthStencil = 0x84F9;

enum class ClearOperation {
    Fv,  // glClearNamedFramebufferfv (GL_DEPTH is the only eligible buffer)
    Iv,  // glClearNamedFramebufferiv (GL_STENCIL is the only eligible buffer)
    Fi,  // glClearNamedFramebufferfi (GL_DEPTH_STENCIL is the only eligible buffer)
};

enum class ClearGateDecision {
    Repair,              // execute the bind + glClearBuffer* + restore fallback
    Disabled,            // Off or safe mode
    UnsupportedBuffer,   // color or invalid buffer enum: never repaired
    InvalidArgument,     // null value or non-zero drawbuffer for depth/stencil
    UnverifiedProfile,   // Auto on a GPU/driver profile not independently verified
    UnverifiedOperation, // Auto on verified profile, but this operation is not verified
};

// Pure operation-specific gate. Auto enables only operations independently
// verified for the exact GPU + driver profile; explicit On is the documented
// force/experimental override for unverified configurations; Off and safe_mode
// always bypass.
ClearGateDecision evaluateClearGate(const Config& config, const HardwareInfo& hardware,
                                   ClearOperation operation, GLenum buffer, GLint drawbuffer,
                                   bool has_value);

// Legacy helpers kept for callers and compatibility. clearWorkaroundEnabled()
// reports whether any Auto-verified/forced workaround mode is active for the
// profile; gatedForBuffer() maps depth/stencil/depth-stencil to fv/iv/fi.
bool clearWorkaroundEnabled(const Config& config, const HardwareInfo& hardware);
bool clearWorkaroundGatedForBuffer(const Config& config, const HardwareInfo& hardware,
                                   GLenum buffer_kind, GLenum expected_buffer);

const char* clearGateDecisionName(ClearGateDecision decision);

}  // namespace arcgl
