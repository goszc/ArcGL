#include "hardware/hardware.h"

#include "interception/context_dispatch.h"

namespace arcgl {

HardwareInfo currentHardwareInfo() {
    return contextDispatch().currentHardwareInfo();
}

}  // namespace arcgl
