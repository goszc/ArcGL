#include "compatibility/clear_policy.h"

namespace arcgl {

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
    if (buffer_kind != expected_buffer) return false;
    return clearWorkaroundEnabled(config, hardware);
}

}  // namespace arcgl
