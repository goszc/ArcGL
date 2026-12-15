#pragma once

#include "core/config.h"
#include "core/gl_types.h"
#include "hardware/profile.h"

namespace arcgl {

// Pure feature gate: explicit On permits local experiments, Auto requires a
// verified hardware/driver profile, Off/safe mode always bypasses.
bool clearWorkaroundEnabled(const Config& config, const HardwareInfo& hardware);

// Buffer-specific gate used by the named-clear wrappers.
bool clearWorkaroundGatedForBuffer(const Config& config, const HardwareInfo& hardware,
                                   GLenum buffer_kind, GLenum expected_buffer);

}  // namespace arcgl
