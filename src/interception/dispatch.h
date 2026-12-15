#pragma once

#include <windows.h>

namespace arcgl {

PROC proxyWglGetProcAddress(LPCSTR name);
PROC proxyWglGetDefaultProcAddress(LPCSTR name);

}  // namespace arcgl
