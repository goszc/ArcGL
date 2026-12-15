#pragma once

#include <string>

namespace arcgl {

struct HardwareInfo {
    std::string vendor;
    std::string renderer;
    std::string version;
    std::string driver_build;
    bool is_intel = false;
    bool is_arc_b580 = false;
    bool verified_framebuffer_profile = false;
    // Operation-specific verification. Auto mode only enables an operation
    // independently verified on this exact GPU + driver profile.
    bool verified_clear_named_fv_depth = false;
    bool verified_clear_named_iv_stencil = false;
    bool verified_clear_named_fi_depth_stencil = false;
    bool detected = false;
};

// Parses GL_VERSION tail "Build x.y.z.w" (for example "3.3.0 - Build 32.0.101.8991").
std::string parseDriverBuild(const std::string& gl_version);

// Pure classification against the verified local profile allowlist.
HardwareInfo classifyHardware(const std::string& vendor, const std::string& renderer,
                              const std::string& version);

}  // namespace arcgl
