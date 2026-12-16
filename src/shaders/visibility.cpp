#include "shaders/visibility.h"

#include <bcrypt.h>
#include <wincrypt.h>
#include <string_view>

#include "core/logger.h"
#include "loader/system_opengl.h"
#include "interception/context_dispatch.h"

namespace arcgl {
namespace {
std::string digest(std::string_view text) {
    unsigned char bytes[32]{};
    DWORD size = sizeof(bytes);
    if (!CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, nullptr,
        reinterpret_cast<const BYTE*>(text.data()), static_cast<DWORD>(text.size()),
        bytes, &size) || size != sizeof(bytes)) return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (auto byte : bytes) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

bool supported(const ContextDispatchTable& table) {
    const auto& hw = table.hardware;
    if (!hw.is_arc_b580 || hw.driver_build != "32.0.101.8991" ||
        hw.renderer != "Intel(R) Arc(TM) B580 Graphics" ||
        !(hw.version.starts_with("3.3.") || hw.version.starts_with("4.6."))) return false;
    // The tested client requests 3.3 while its ICD accepts the original GLSL 460
    // shader. Verify the extension before querying extension-specific enums.
    const auto get = table.clear_driver.get_integerv;
    const auto raw = systemOpenGL().resolveProc("glGetStringi");
    if (!get || isInvalidProc(raw)) return false;
    using GetStringi = const GLubyte* (APIENTRY*)(GLenum, GLuint);
    const auto indexed = reinterpret_cast<GetStringi>(raw);
    GLint count = 0;
    get(0x821D, &count);  // GL_NUM_EXTENSIONS
    for (GLint i = 0; i < count; ++i) {
        auto name = reinterpret_cast<const char*>(indexed(kGlExtensions, static_cast<GLuint>(i)));
        if (!name || std::string_view(name) != "GL_KHR_shader_subgroup") continue;
        GLint stages = 0, features = 0;
        get(0x9533, &stages);    // GL_SUBGROUP_SUPPORTED_STAGES_KHR
        get(0x9534, &features);  // GL_SUBGROUP_SUPPORTED_FEATURES_KHR
        constexpr GLint required = 1 | 2 | 8;  // basic, vote, ballot
        return (stages & 2) != 0 && (features & required) == required;
    }
    return false;
}

// Voxy emits two otherwise identical fragment sources, depending on the
// pipeline's TAA define. Both fingerprints include all driver defines.
std::string_view fingerprint(std::string_view src) {
    if (src.size() == 443) return "590c5766ca2763f797f10601a01ac1197ecf5a92160cebf7ddde405680373e03";
    if (src.size() == 430) return "2e1e8fac8fb1015ef9ffa3911a4c844df3885737b1e963a4a98a6de0549eae6a";
    return {};
}

std::string transform(std::string_view src) {
    const auto expected = fingerprint(src);
    if (expected.empty() || !src.starts_with("#version 460 core") ||
        src.find("visibilityData[id] = value;") == src.npos || digest(src) != expected) return {};
    constexpr std::string_view entry = "void main()";
    const auto start = src.find(entry);
    const auto line = src.find('\n');
    if (start == src.npos || line >= start || start != src.rfind(entry)) return {};
    std::string out(src);
    out.replace(start, entry.size(), "void arcglOriginal()");
    out.insert(line + 1, R"(#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_vote : require
#extension GL_KHR_shader_subgroup_ballot : require
)");
    out += R"(
void main() {
    bool live = !gl_HelperInvocation;
    bool sameId = subgroupAllEqual(id);
    bool sameValue = subgroupAllEqual(value);
    uvec4 writers = subgroupBallot(live);
    if (!live) return;
    if (sameId && sameValue && gl_SubgroupInvocationID != subgroupBallotFindLSB(writers)) return;
    arcglOriginal();
}
)";
    return out;
}
}  // namespace

void APIENTRY wrappedShaderSource(GLuint shader, GLsizei count, const char* const* strings,
                                 const GLint* lengths) {
    auto table = acquireCurrentDispatchTable();
    if (!table || !table->shader_source) return;
    auto real = reinterpret_cast<decltype(&wrappedShaderSource)>(table->shader_source);
    try {
        // Split sources pass through unchanged.
        if (count == 1 && strings && *strings) {
            const auto src = lengths && *lengths >= 0
                ? std::string_view(*strings, static_cast<size_t>(*lengths)) : std::string_view(*strings);
            auto out = transform(src);
            if (!out.empty() && !supported(*table)) {
                logLine("native visibility skipped: unsupported context " + table->hardware.version);
            } else if (!out.empty()) {
                const char* code = out.data();
                const auto size = static_cast<GLint>(out.size());
                logLine("native visibility applied sha256=" + std::string(fingerprint(src)));
                real(shader, 1, &code, &size);
                return;
            }
        }
    } catch (...) {
        // Allocation or logging failure must leave the application source intact.
    }
    real(shader, count, strings, lengths);
}
}  // namespace arcgl
