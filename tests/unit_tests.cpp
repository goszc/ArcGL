#include <cstdio>
#include <cstdlib>
#include <string>

#include "compatibility/clear_policy.h"
#include "core/config.h"
#include "hardware/profile.h"

namespace {

int g_failures = 0;

void expect(bool condition, const char* message) {
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

void testConfigDefaults() {
    const arcgl::Config config = arcgl::parseConfigText("");
    expect(!config.safe_mode, "safe_mode defaults off");
    expect(!config.profiling, "profiling defaults off");
    expect(!config.state_cache, "state_cache defaults off");
    expect(config.framebuffer_clear_workaround == arcgl::TriState::Auto,
           "framebuffer_clear_workaround defaults auto");
    expect(!config.indirect_draw_workaround, "indirect_draw_workaround defaults off");
    expect(!config.shader_cache, "shader_cache defaults off");
    expect(!config.experimental, "experimental defaults off");
    expect(config.profile == "auto", "profile defaults auto");
}

void testConfigParsing() {
    const std::string text =
        "# comment\n"
        "; another comment\n"
        "[arcgl]\n"
        "safe_mode = true\n"
        "profiling=1\n"
        "state_cache=on\n"
        "framebuffer_clear_workaround=auto\n"
        "indirect_draw_workaround=false\n"
        "shader_cache=TRUE\n"
        "experimental=yes\n"
        "profile=intel-b580\n"
        "unknown_key=whatever\n"
        "malformed line without equals\n"
        "profiling=not_a_bool\n";
    const arcgl::Config config = arcgl::parseConfigText(text);
    expect(config.safe_mode, "safe_mode parsed");
    expect(config.profiling, "profiling parsed");
    expect(config.state_cache, "state_cache parsed");
    expect(config.framebuffer_clear_workaround == arcgl::TriState::Auto, "tri-state auto parsed");
    expect(!config.indirect_draw_workaround, "false parsed");
    expect(config.shader_cache, "shader_cache parsed");
    expect(config.experimental, "experimental parsed");
    expect(config.profile == "intel-b580", "profile parsed");

    arcgl::Config forced = arcgl::parseConfigText(
        "framebuffer_clear_workaround=1\n");
    expect(forced.framebuffer_clear_workaround == arcgl::TriState::On, "tri-state on parsed");
    forced = arcgl::parseConfigText("framebuffer_clear_workaround=off\n");
    expect(forced.framebuffer_clear_workaround == arcgl::TriState::Off, "tri-state off parsed");
}

void testDriverBuildParsing() {
    expect(arcgl::parseDriverBuild("3.3.0 - Build 32.0.101.8991") == "32.0.101.8991",
           "parse 3.3 driver build");
    expect(arcgl::parseDriverBuild("4.6.0 - Build 32.0.101.8991") == "32.0.101.8991",
           "parse 4.6 driver build");
    expect(arcgl::parseDriverBuild("4.6.0 - Build 32.0.101.8991.") == "32.0.101.8991",
           "strip trailing dot");
    expect(arcgl::parseDriverBuild("4.6.0 NVIDIA 560.94").empty(), "no build without marker");
    expect(arcgl::parseDriverBuild("").empty(), "empty version");
}

void testHardwareClassification() {
    const arcgl::HardwareInfo b580 = arcgl::classifyHardware(
        "Intel", "Intel(R) Arc(TM) B580 Graphics", "3.3.0 - Build 32.0.101.8991");
    expect(b580.is_intel, "b580 intel");
    expect(b580.is_arc_b580, "b580 detected");
    expect(b580.driver_build == "32.0.101.8991", "b580 driver parsed");
    expect(b580.verified_framebuffer_profile, "b580 8991 is verified profile");

    const arcgl::HardwareInfo old_driver = arcgl::classifyHardware(
        "Intel", "Intel(R) Arc(TM) B580 Graphics", "3.3.0 - Build 32.0.101.8974");
    expect(old_driver.is_arc_b580, "b580 old driver still b580");
    expect(!old_driver.verified_framebuffer_profile, "unverified driver not auto-enabled");

    const arcgl::HardwareInfo other_intel = arcgl::classifyHardware(
        "Intel", "Intel(R) UHD Graphics 770", "3.3.0 - Build 32.0.101.8991");
    expect(!other_intel.is_arc_b580, "non-B580 not classified as B580");
    expect(!other_intel.verified_framebuffer_profile, "non-B580 not auto-enabled");

    const arcgl::HardwareInfo software = arcgl::classifyHardware(
        "Microsoft Corporation", "GDI Generic", "1.1.0");
    expect(!software.is_intel, "GDI Generic not Intel");
    expect(!software.verified_framebuffer_profile, "GDI Generic not enabled");
}

void testClearPolicy() {
    using arcgl::ClearGateDecision;
    using arcgl::ClearOperation;
    const arcgl::HardwareInfo verified =
        arcgl::classifyHardware("Intel", "Intel(R) Arc(TM) B580 Graphics", "3.3.0 - Build 32.0.101.8991");
    const arcgl::HardwareInfo unverified =
        arcgl::classifyHardware("Intel", "Intel(R) Arc(TM) B580 Graphics", "3.3.0 - Build 32.0.101.8974");
    const arcgl::HardwareInfo other_gpu =
        arcgl::classifyHardware("Intel", "Intel(R) UHD Graphics 770", "3.3.0 - Build 32.0.101.8991");

    expect(arcgl::kClearBufferStencil == 0x1802, "clear buffer GL_STENCIL constant is 0x1802");
    expect(arcgl::kClearBufferDepth == 0x1801, "clear buffer GL_DEPTH constant is 0x1801");
    expect(arcgl::kClearBufferDepthStencil == 0x84F9, "clear buffer GL_DEPTH_STENCIL constant is 0x84F9");
    expect(verified.verified_framebuffer_profile, "b580 8991 profile verified");
    expect(verified.verified_clear_named_fv_depth, "b580 8991 fv depth independently verified");
    expect(!verified.verified_clear_named_iv_stencil, "b580 8991 iv stencil not auto-verified");
    expect(!verified.verified_clear_named_fi_depth_stencil, "b580 8991 fi depth-stencil not auto-verified");
    expect(!unverified.verified_clear_named_fv_depth, "unverified driver fv depth flag off");

    arcgl::Config auto_cfg;
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Fv, arcgl::kClearBufferDepth, 0, true) ==
               ClearGateDecision::Repair,
           "auto+verified+fv depth repaired");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Iv, arcgl::kClearBufferStencil, 0, true) ==
               ClearGateDecision::UnverifiedOperation,
           "auto+verified+iv stencil pass-through (operation not verified)");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Fi, arcgl::kClearBufferDepthStencil, 0, true) ==
               ClearGateDecision::UnverifiedOperation,
           "auto+verified+fi depth-stencil pass-through (operation not verified)");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Fv, arcgl::kGlColor, 0, true) ==
               ClearGateDecision::UnsupportedBuffer,
           "auto+verified+fv color unsupported buffer");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Iv, arcgl::kGlColor, 0, true) ==
               ClearGateDecision::UnsupportedBuffer,
           "auto+verified+iv color unsupported buffer");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Fi, arcgl::kGlColor, 0, true) ==
               ClearGateDecision::UnsupportedBuffer,
           "auto+verified+fi color unsupported buffer");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Fv, arcgl::kClearBufferDepth, 1, true) ==
               ClearGateDecision::InvalidArgument,
           "auto+verified+depth drawbuffer != 0 pass-through");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Fv, arcgl::kClearBufferDepth, 0, false) ==
               ClearGateDecision::InvalidArgument,
           "auto+verified+null value pass-through");
    expect(arcgl::evaluateClearGate(auto_cfg, verified, ClearOperation::Iv, arcgl::kClearBufferStencil, 0, false) ==
               ClearGateDecision::InvalidArgument,
           "auto+verified+iv null value pass-through");

    expect(arcgl::evaluateClearGate(auto_cfg, unverified, ClearOperation::Fv, arcgl::kClearBufferDepth, 0, true) ==
               ClearGateDecision::UnverifiedProfile,
           "auto+unverified driver pass-through");
    expect(arcgl::evaluateClearGate(auto_cfg, unverified, ClearOperation::Iv, arcgl::kClearBufferStencil, 0, true) ==
               ClearGateDecision::UnverifiedProfile,
           "auto+unverified driver iv pass-through");
    expect(arcgl::evaluateClearGate(auto_cfg, other_gpu, ClearOperation::Fv, arcgl::kClearBufferDepth, 0, true) ==
               ClearGateDecision::UnverifiedProfile,
           "auto+non-B580 pass-through");
    expect(arcgl::evaluateClearGate(auto_cfg, arcgl::HardwareInfo{}, ClearOperation::Fv, arcgl::kClearBufferDepth, 0,
                                    true) == ClearGateDecision::UnverifiedProfile,
           "auto+unknown hardware pass-through");

    expect(arcgl::clearWorkaroundGatedForBuffer(auto_cfg, verified, arcgl::kClearBufferDepth, arcgl::kClearBufferDepth),
           "legacy gate auto+verified+depth enabled");
    expect(!arcgl::clearWorkaroundGatedForBuffer(auto_cfg, verified, arcgl::kClearBufferStencil, arcgl::kClearBufferStencil),
           "legacy gate auto+verified+iv stencil disabled");
    expect(!arcgl::clearWorkaroundGatedForBuffer(auto_cfg, verified, arcgl::kClearBufferDepthStencil, arcgl::kClearBufferDepthStencil),
           "legacy gate auto+verified+fi depth-stencil disabled");
    expect(!arcgl::clearWorkaroundGatedForBuffer(auto_cfg, verified, arcgl::kGlColor, arcgl::kClearBufferDepth),
           "color buffer not gated as depth");
    expect(!arcgl::clearWorkaroundGatedForBuffer(auto_cfg, unverified, arcgl::kClearBufferDepth, arcgl::kClearBufferDepth),
           "auto+unverified disabled");

    arcgl::Config safe = arcgl::parseConfigText("safe_mode=1\nframebuffer_clear_workaround=1\n");
    expect(arcgl::evaluateClearGate(safe, verified, ClearOperation::Fv, arcgl::kClearBufferDepth, 0, true) ==
               ClearGateDecision::Disabled,
           "safe mode overrides explicit on (fv)");
    expect(arcgl::evaluateClearGate(safe, verified, ClearOperation::Iv, arcgl::kClearBufferStencil, 0, true) ==
               ClearGateDecision::Disabled,
           "safe mode overrides explicit on (iv)");
    expect(arcgl::evaluateClearGate(safe, verified, ClearOperation::Fi, arcgl::kClearBufferDepthStencil, 0, true) ==
               ClearGateDecision::Disabled,
           "safe mode overrides explicit on (fi)");
    expect(!arcgl::clearWorkaroundGatedForBuffer(safe, verified, arcgl::kClearBufferDepth, arcgl::kClearBufferDepth),
           "safe mode legacy gate disabled");

    arcgl::Config on = arcgl::parseConfigText("framebuffer_clear_workaround=on\n");
    expect(arcgl::evaluateClearGate(on, unverified, ClearOperation::Fv, arcgl::kClearBufferDepth, 0, true) ==
               ClearGateDecision::Repair,
           "explicit on forces fv depth on unverified driver");
    expect(arcgl::evaluateClearGate(on, unverified, ClearOperation::Iv, arcgl::kClearBufferStencil, 0, true) ==
               ClearGateDecision::Repair,
           "explicit on forces iv stencil override");
    expect(arcgl::evaluateClearGate(on, unverified, ClearOperation::Fi, arcgl::kClearBufferDepthStencil, 0, true) ==
               ClearGateDecision::Repair,
           "explicit on forces fi depth-stencil override");
    expect(arcgl::evaluateClearGate(on, unverified, ClearOperation::Fv, arcgl::kGlColor, 0, true) ==
               ClearGateDecision::UnsupportedBuffer,
           "explicit on still never repairs color");
    expect(arcgl::evaluateClearGate(on, verified, ClearOperation::Fi, arcgl::kClearBufferDepthStencil, 2, true) ==
               ClearGateDecision::InvalidArgument,
           "explicit on still passes invalid drawbuffer through");
    expect(arcgl::clearWorkaroundGatedForBuffer(on, unverified, arcgl::kClearBufferDepth, arcgl::kClearBufferDepth),
           "explicit on permits depth experiment");
    expect(arcgl::clearWorkaroundGatedForBuffer(on, unverified, arcgl::kClearBufferStencil, arcgl::kClearBufferStencil),
           "explicit on permits iv experiment");
    expect(arcgl::clearWorkaroundGatedForBuffer(on, unverified, arcgl::kClearBufferDepthStencil, arcgl::kClearBufferDepthStencil),
           "explicit on permits fi experiment");

    arcgl::Config off = arcgl::parseConfigText("framebuffer_clear_workaround=off\n");
    expect(arcgl::evaluateClearGate(off, verified, ClearOperation::Fv, arcgl::kClearBufferDepth, 0, true) ==
               ClearGateDecision::Disabled,
           "explicit off disables verified profile fv");
    expect(arcgl::evaluateClearGate(off, verified, ClearOperation::Iv, arcgl::kClearBufferStencil, 0, true) ==
               ClearGateDecision::Disabled,
           "explicit off disables verified profile iv");
    expect(arcgl::evaluateClearGate(off, verified, ClearOperation::Fi, arcgl::kClearBufferDepthStencil, 0, true) ==
               ClearGateDecision::Disabled,
           "explicit off disables verified profile fi");
}

}  // namespace

int main() {
    testConfigDefaults();
    testConfigParsing();
    testDriverBuildParsing();
    testHardwareClassification();
    testClearPolicy();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d unit test failure(s)\n", g_failures);
        return 1;
    }
    std::printf("arcgl_unit_tests: PASS\n");
    return 0;
}
