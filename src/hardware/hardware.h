#pragma once

#include "hardware/profile.h"

namespace arcgl {

// Queries the genuine driver for the current context and caches per context.
const HardwareInfo& currentHardwareInfo();

}  // namespace arcgl
