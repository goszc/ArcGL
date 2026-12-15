#pragma once

#include <windows.h>

#include "core/config.h"

namespace arcgl {

void setSelfModule(HMODULE module);
HMODULE selfModule();

// Thread-safe lazy configuration load. No loader-lock work is performed here.
const Config& runtimeConfig();

}  // namespace arcgl
