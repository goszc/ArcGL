#include "hardware/profile.h"

#include <algorithm>
#include <cctype>

namespace arcgl {
namespace {

std::string toLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool containsIgnoreCase(const std::string& haystack, const std::string& needle) {
    return toLower(haystack).find(toLower(needle)) != std::string::npos;
}

}  // namespace

std::string parseDriverBuild(const std::string& gl_version) {
    const std::string lowered = toLower(gl_version);
    const size_t build_pos = lowered.find("build ");
    if (build_pos == std::string::npos) return {};
    size_t i = build_pos + 6;
    while (i < gl_version.size() && std::isspace(static_cast<unsigned char>(gl_version[i]))) ++i;
    std::string out;
    while (i < gl_version.size()) {
        const unsigned char c = static_cast<unsigned char>(gl_version[i]);
        if (std::isdigit(c) || c == '.') {
            out.push_back(static_cast<char>(c));
            ++i;
        } else {
            break;
        }
    }
    while (!out.empty() && out.back() == '.') out.pop_back();
    return out;
}

HardwareInfo classifyHardware(const std::string& vendor, const std::string& renderer,
                              const std::string& version) {
    HardwareInfo info;
    info.vendor = vendor;
    info.renderer = renderer;
    info.version = version;
    info.driver_build = parseDriverBuild(version);
    info.detected = !vendor.empty() || !renderer.empty() || !version.empty();
    info.is_intel = containsIgnoreCase(vendor, "intel") && containsIgnoreCase(renderer, "intel");
    const bool arc = containsIgnoreCase(renderer, "arc");
    const bool b580 = containsIgnoreCase(renderer, "b580");
    info.is_arc_b580 = info.is_intel && arc && b580;

    // Verified allowlist. Extend only after local hardware validation on the
    // exact renderer + driver build, and document in EXPERIMENTS.md.
    static constexpr const char* kVerifiedDriversForB580[] = {
        "32.0.101.8991",
    };
    for (const char* driver : kVerifiedDriversForB580) {
        if (info.is_arc_b580 && info.driver_build == driver) {
            info.verified_framebuffer_profile = true;
            // EXP-0001 and the 121-case differential matrix confirmed only
            // glClearNamedFramebufferfv(GL_DEPTH) fails when the target is
            // unbound (DSA immutable and classic mutable targets alike).
            // iv/fi pass natively and stay pass-through under Auto.
            info.verified_clear_named_fv_depth = true;
            info.verified_clear_named_iv_stencil = false;
            info.verified_clear_named_fi_depth_stencil = false;
            break;
        }
    }
    return info;
}

}  // namespace arcgl
