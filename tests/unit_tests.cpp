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
    const arcgl::HardwareInfo verified =
        arcgl::classifyHardware("Intel", "Intel(R) Arc(TM) B580 Graphics", "3.3.0 - Build 32.0.101.8991");
    const arcgl::HardwareInfo unverified =
        arcgl::classifyHardware("Intel", "Intel(R) Arc(TM) B580 Graphics", "3.3.0 - Build 32.0.101.8974");

    arcgl::Config auto_cfg;
    expect(arcgl::clearWorkaroundGatedForBuffer(auto_cfg, verified, arcgl::kGlDepth, arcgl::kGlDepth),
           "auto+verified+depth enabled");
    expect(!arcgl::clearWorkaroundGatedForBuffer(auto_cfg, verified, arcgl::kGlColor, arcgl::kGlDepth),
           "color buffer not gated as depth");
    expect(!arcgl::clearWorkaroundGatedForBuffer(auto_cfg, unverified, arcgl::kGlDepth, arcgl::kGlDepth),
           "auto+unverified disabled");

    arcgl::Config safe = arcgl::parseConfigText("safe_mode=1\nframebuffer_clear_workaround=1\n");
    expect(!arcgl::clearWorkaroundGatedForBuffer(safe, verified, arcgl::kGlDepth, arcgl::kGlDepth),
           "safe mode overrides explicit on");

    arcgl::Config on = arcgl::parseConfigText("framebuffer_clear_workaround=on\n");
    expect(arcgl::clearWorkaroundGatedForBuffer(on, unverified, arcgl::kGlDepth, arcgl::kGlDepth),
           "explicit on permits experiment");

    arcgl::Config off = arcgl::parseConfigText("framebuffer_clear_workaround=off\n");
    expect(!arcgl::clearWorkaroundGatedForBuffer(off, verified, arcgl::kGlDepth, arcgl::kGlDepth),
           "explicit off disables verified profile");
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
