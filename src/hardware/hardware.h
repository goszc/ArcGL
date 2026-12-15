#pragma once

#include "hardware/profile.h"

namespace arcgl {

// Hardware profile for the currently active context, resolved through the
// per-context dispatch manager and keyed by HGLRC identity + generation.
// Returns an empty (undetected) profile when no context is current.
HardwareInfo currentHardwareInfo();

}  // namespace arcgl
