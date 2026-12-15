#include "hardware/hardware.h"

#include <mutex>
#include <set>
#include <string>

#include "core/gl_types.h"
#include "core/logger.h"
#include "loader/system_opengl.h"

namespace arcgl {
namespace {

std::string copyGlString(PROC proc, GLenum name) {
    if (isInvalidProc(proc)) return {};
    auto fn = reinterpret_cast<PfnGetString>(proc);
    const GLubyte* value = fn(name);
    return value ? reinterpret_cast<const char*>(value) : "";
}

void logProfileOnce(const HardwareInfo& info) {
    static std::mutex mutex;
    static std::set<std::string> seen;
    const std::string key = info.vendor + "|" + info.renderer + "|" + info.version;
    std::lock_guard<std::mutex> lock(mutex);
    if (!seen.insert(key).second) return;
    logLine("hardware: vendor=\"" + info.vendor + "\" renderer=\"" + info.renderer +
            "\" version=\"" + info.version + "\" driver=\"" + info.driver_build +
            "\" intel=" + (info.is_intel ? "true" : "false") +
            " b580=" + (info.is_arc_b580 ? "true" : "false") +
            " verifiedFramebufferProfile=" + (info.verified_framebuffer_profile ? "true" : "false"));
}

}  // namespace

const HardwareInfo& currentHardwareInfo() {
    thread_local HGLRC last_context = nullptr;
    thread_local HardwareInfo cached;

    SystemOpenGL& system = systemOpenGL();
    HGLRC context = nullptr;
    if (system.ensureLoaded()) {
        if (PROC current = system.getExport("wglGetCurrentContext"); !isInvalidProc(current)) {
            auto fn = reinterpret_cast<HGLRC(APIENTRY*)()>(current);
            context = fn();
        }
    }
    if (context != nullptr && context == last_context && cached.detected) {
        return cached;
    }
    last_context = context;
    cached = HardwareInfo{};
    if (context == nullptr || system.module() == nullptr) {
        return cached;
    }

    const PROC get_string = system.resolveProc("glGetString");
    const std::string vendor = copyGlString(get_string, kGlVendor);
    const std::string renderer = copyGlString(get_string, kGlRenderer);
    const std::string version = copyGlString(get_string, kGlVersion);
    if (vendor.empty() && renderer.empty() && version.empty()) {
        return cached;
    }
    cached = classifyHardware(vendor, renderer, version);
    logProfileOnce(cached);
    return cached;
}

}  // namespace arcgl
