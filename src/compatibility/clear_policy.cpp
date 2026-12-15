#include "compatibility/clear_policy.h"

namespace arcgl {
namespace {

bool eligibleBuffer(ClearOperation operation, GLenum buffer) {
    switch (operation) {
        case ClearOperation::Fv:
            // GL_COLOR and invalid enums pass through with genuine driver errors.
            return buffer == kClearBufferDepth;
        case ClearOperation::Iv:
            return buffer == kClearBufferStencil;
        case ClearOperation::Fi:
            return buffer == kClearBufferDepthStencil;
    }
    return false;
}

bool operationVerified(const HardwareInfo& hardware, ClearOperation operation) {
    if (!hardware.verified_framebuffer_profile) return false;
    switch (operation) {
        case ClearOperation::Fv:
            return hardware.verified_clear_named_fv_depth;
        case ClearOperation::Iv:
            return hardware.verified_clear_named_iv_stencil;
        case ClearOperation::Fi:
            return hardware.verified_clear_named_fi_depth_stencil;
    }
    return false;
}

}  // namespace

ClearGateDecision evaluateClearGate(const Config& config, const HardwareInfo& hardware,
                                   ClearOperation operation, GLenum buffer, GLint drawbuffer,
                                   bool has_value) {
    if (config.safe_mode || config.framebuffer_clear_workaround == TriState::Off) {
        return ClearGateDecision::Disabled;
    }
    if (!eligibleBuffer(operation, buffer)) {
        return ClearGateDecision::UnsupportedBuffer;
    }
    // For GL_DEPTH/GL_STENCIL/GL_DEPTH_STENCIL, drawbuffer must be zero.
    if (drawbuffer != 0) {
        return ClearGateDecision::InvalidArgument;
    }
    if (operation != ClearOperation::Fi && !has_value) {
        return ClearGateDecision::InvalidArgument;
    }
    switch (config.framebuffer_clear_workaround) {
        case TriState::On:
            return ClearGateDecision::Repair;
        case TriState::Auto:
            if (!hardware.verified_framebuffer_profile) {
                return ClearGateDecision::UnverifiedProfile;
            }
            if (!operationVerified(hardware, operation)) {
                return ClearGateDecision::UnverifiedOperation;
            }
            return ClearGateDecision::Repair;
        case TriState::Off:
            return ClearGateDecision::Disabled;
    }
    return ClearGateDecision::Disabled;
}

bool clearWorkaroundEnabled(const Config& config, const HardwareInfo& hardware) {
    if (config.safe_mode) return false;
    switch (config.framebuffer_clear_workaround) {
        case TriState::Off: return false;
        case TriState::On: return true;
        case TriState::Auto: return hardware.verified_framebuffer_profile;
    }
    return false;
}

bool clearWorkaroundGatedForBuffer(const Config& config, const HardwareInfo& hardware,
                                   GLenum buffer_kind, GLenum expected_buffer) {
    ClearOperation operation;
    if (expected_buffer == kClearBufferDepth) {
        operation = ClearOperation::Fv;
    } else if (expected_buffer == kClearBufferStencil) {
        operation = ClearOperation::Iv;
    } else if (expected_buffer == kClearBufferDepthStencil) {
        operation = ClearOperation::Fi;
    } else {
        return false;
    }
    if (buffer_kind != expected_buffer) return false;
    return evaluateClearGate(config, hardware, operation, buffer_kind, 0, true) ==
           ClearGateDecision::Repair;
}

const char* clearGateDecisionName(ClearGateDecision decision) {
    switch (decision) {
        case ClearGateDecision::Repair: return "repair";
        case ClearGateDecision::Disabled: return "disabled";
        case ClearGateDecision::UnsupportedBuffer: return "unsupported_buffer";
        case ClearGateDecision::InvalidArgument: return "invalid_argument";
        case ClearGateDecision::UnverifiedProfile: return "unverified_profile";
        case ClearGateDecision::UnverifiedOperation: return "unverified_operation";
    }
    return "unknown";
}

}  // namespace arcgl
