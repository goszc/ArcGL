#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "compatibility/clear_policy.h"
#include "core/config.h"
#include "core/gl_types.h"
#include "hardware/profile.h"
#include "interception/context_dispatch.h"
#include "interception/dispatch_policy.h"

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

// ---------------------------------------------------------------------------
// Fake context/resolver world for ContextDispatchManager and dispatch policy.
// ---------------------------------------------------------------------------

const char* const kKnownNames[] = {
    "glClearNamedFramebufferfv",
    "glClearNamedFramebufferiv",
    "glClearNamedFramebufferfi",
    "glMultiDrawElementsIndirectCountARB",
    "glMultiDrawElementsIndirectCount",
    "wglCreateContextAttribsARB",
    "wglMakeContextCurrentARB",
    "wglMakeContextCurrentEXT",
    "glIsFramebuffer",
    "glGetIntegerv",
    "glBindFramebuffer",
    "glClearBufferfv",
    "glClearBufferiv",
    "glClearBufferfi",
    "glGetString",
};

struct FakeContext {
    uintptr_t token_base = 0x100000;
    std::string vendor = "Intel";
    std::string renderer = "Intel(R) Arc(TM) B580 Graphics";
    std::string version = "3.3.0 - Build 32.0.101.8991";
    std::set<std::string> missing;
    std::map<std::string, uintptr_t> overrides;
};

struct FakeWorld {
    std::map<HGLRC, FakeContext> contexts;

    FakeContext* find(HGLRC handle) {
        auto it = contexts.find(handle);
        return it == contexts.end() ? nullptr : &it->second;
    }
    const FakeContext* find(HGLRC handle) const {
        auto it = contexts.find(handle);
        return it == contexts.end() ? nullptr : &it->second;
    }
    uintptr_t tokenFor(HGLRC handle, const char* name) const {
        const FakeContext* context = find(handle);
        if (context == nullptr || name == nullptr) return 0;
        for (size_t i = 0; i < sizeof(kKnownNames) / sizeof(kKnownNames[0]); ++i) {
            if (std::strcmp(name, kKnownNames[i]) == 0) {
                return context->token_base + static_cast<uintptr_t>(i + 1) * 0x20;
            }
        }
        uint64_t hash = 1469598103934665603ULL;
        for (const char* p = name; *p != '\0'; ++p) {
            hash ^= static_cast<unsigned char>(*p);
            hash *= 1099511628211ULL;
        }
        return context->token_base + 0x4000 + static_cast<uintptr_t>(hash % 0x1000) * 0x10;
    }
};

FakeWorld* g_fake_world = nullptr;
thread_local HGLRC g_fake_current = nullptr;

const arcgl::GLubyte* APIENTRY fakeGlGetString(arcgl::GLenum name) {
    if (g_fake_world == nullptr) return nullptr;
    const FakeContext* context = g_fake_world->find(g_fake_current);
    if (context == nullptr) return nullptr;
    const std::string* value = nullptr;
    if (name == arcgl::kGlVendor) value = &context->vendor;
    else if (name == arcgl::kGlRenderer) value = &context->renderer;
    else if (name == arcgl::kGlVersion) value = &context->version;
    if (value == nullptr || value->empty()) return nullptr;
    return reinterpret_cast<const arcgl::GLubyte*>(value->c_str());
}

HGLRC fakeGetCurrentContext() {
    return g_fake_current;
}

PROC fakeResolveProc(const char* name) {
    if (g_fake_world == nullptr || name == nullptr) return nullptr;
    const FakeContext* context = g_fake_world->find(g_fake_current);
    if (context == nullptr) return nullptr;
    if (context->missing.count(name) != 0) return nullptr;
    const auto override_it = context->overrides.find(name);
    if (override_it != context->overrides.end()) {
        return reinterpret_cast<PROC>(override_it->second);
    }
    if (std::strcmp(name, "glGetString") == 0) {
        return reinterpret_cast<PROC>(&fakeGlGetString);
    }
    return reinterpret_cast<PROC>(g_fake_world->tokenFor(g_fake_current, name));
}

arcgl::ContextDispatchEnvironment fakeEnvironment() {
    arcgl::ContextDispatchEnvironment environment;
    environment.get_current_context = &fakeGetCurrentContext;
    environment.resolve_proc = &fakeResolveProc;
    return environment;
}

void* fakeProc(const FakeWorld& world, HGLRC handle, const char* name) {
    return reinterpret_cast<void*>(world.tokenFor(handle, name));
}

arcgl::DispatchWrappers fakeWrappers() {
    arcgl::DispatchWrappers wrappers;
    auto fake = [](uintptr_t value) { return reinterpret_cast<PROC>(value); };
    wrappers.shader_source = fake(0x100C00);
    wrappers.clear_named_framebuffer_fv = fake(0x100100);
    wrappers.clear_named_framebuffer_iv = fake(0x100200);
    wrappers.clear_named_framebuffer_fi = fake(0x100300);
    wrappers.multi_draw_count_arb = fake(0x100400);
    wrappers.multi_draw_count_core = fake(0x100500);
    wrappers.wgl_create_context = fake(0x100600);
    wrappers.wgl_delete_context = fake(0x100700);
    wrappers.wgl_make_current = fake(0x100800);
    wrappers.wgl_create_context_attribs_arb = fake(0x100900);
    wrappers.wgl_make_context_current_arb = fake(0x100A00);
    wrappers.wgl_make_context_current_ext = fake(0x100B00);
    return wrappers;
}

void testDispatchPolicySelection() {
    const arcgl::DispatchWrappers wrappers = fakeWrappers();
    arcgl::Config config;  // defaults: Auto clear, profiling/indirect off, safe_mode off
    const PROC genuine_clear_fv = reinterpret_cast<PROC>(0x200100);
    const PROC genuine_clear_iv = reinterpret_cast<PROC>(0x200200);
    const PROC genuine_clear_fi = reinterpret_cast<PROC>(0x200300);
    const PROC genuine_arb = reinterpret_cast<PROC>(0x200400);
    const PROC genuine_core = reinterpret_cast<PROC>(0x200500);
    const PROC genuine_other = reinterpret_cast<PROC>(0x200600);
    auto source = [&](const char* settings) {
        return arcgl::selectDispatchProc("glShaderSource", genuine_other,
                                         arcgl::parseConfigText(settings), wrappers).proc;
    };
    expect(source("") == genuine_other && source("experimental=1") == genuine_other &&
               source("raster_election=1") == genuine_other,
           "Shader election requires both opt-ins");
    expect(source("experimental=1\nraster_election=1") == wrappers.shader_source,
           "Explicit shader election selects native wrapper");
    expect(source("experimental=1\nraster_election=1\nsafe_mode=1") == genuine_other,
           "Safe mode overrides shader election");
    const PROC genuine_create = reinterpret_cast<PROC>(0x200700);
    const PROC genuine_delete = reinterpret_cast<PROC>(0x200800);
    const PROC genuine_make = reinterpret_cast<PROC>(0x200900);
    const PROC genuine_attribs = reinterpret_cast<PROC>(0x200A00);
    const PROC genuine_mca = reinterpret_cast<PROC>(0x200B00);
    const PROC genuine_mce = reinterpret_cast<PROC>(0x200C00);

    expect(arcgl::selectDispatchProc("glClearNamedFramebufferfv", genuine_clear_fv, config, wrappers).proc ==
               wrappers.clear_named_framebuffer_fv &&
               arcgl::selectDispatchProc("glClearNamedFramebufferfv", genuine_clear_fv, config, wrappers).wrapped,
           "auto dispatch wraps clear fv");
    expect(arcgl::selectDispatchProc("glClearNamedFramebufferiv", genuine_clear_iv, config, wrappers).proc ==
               wrappers.clear_named_framebuffer_iv,
           "dispatch wraps clear iv");
    expect(arcgl::selectDispatchProc("glClearNamedFramebufferfi", genuine_clear_fi, config, wrappers).proc ==
               wrappers.clear_named_framebuffer_fi,
           "dispatch wraps clear fi");
    expect(arcgl::selectDispatchProc("glMultiDrawElementsIndirectCountARB", genuine_arb, config, wrappers).proc ==
               genuine_arb,
           "indirect ARB passes through by default");
    expect(arcgl::selectDispatchProc("glMultiDrawElementsIndirectCount", genuine_core, config, wrappers).proc ==
               genuine_core,
           "indirect core passes through by default");
    expect(arcgl::selectDispatchProc("glGetString", genuine_other, config, wrappers).proc == genuine_other &&
               !arcgl::selectDispatchProc("glGetString", genuine_other, config, wrappers).wrapped,
           "unknown/unwrapped name returns genuine pointer unchanged");

    // Aliases are distinct wrappers and each maps only its own name.
    arcgl::Config profiling = config;
    profiling.profiling = true;
    const auto arb_sel = arcgl::selectDispatchProc("glMultiDrawElementsIndirectCountARB", genuine_arb, profiling,
                                                   wrappers);
    const auto core_sel =
        arcgl::selectDispatchProc("glMultiDrawElementsIndirectCount", genuine_core, profiling, wrappers);
    expect(arb_sel.proc == wrappers.multi_draw_count_arb && arb_sel.wrapped, "profiling wraps ARB alias");
    expect(core_sel.proc == wrappers.multi_draw_count_core && core_sel.wrapped, "profiling wraps core alias");
    expect(arb_sel.proc != core_sel.proc, "ARB and core wrappers stay distinct");
    arcgl::Config indirect = config;
    indirect.indirect_draw_workaround = true;
    expect(arcgl::selectDispatchProc("glMultiDrawElementsIndirectCountARB", genuine_arb, indirect, wrappers).proc ==
               wrappers.multi_draw_count_arb,
           "indirect flag wraps ARB alias");
    expect(arcgl::selectDispatchProc("glMultiDrawElementsIndirectCount", genuine_core, indirect, wrappers).proc ==
               wrappers.multi_draw_count_core,
           "indirect flag wraps core alias");

    // Explicit clear off disables wrappers; safe mode returns genuine pointers
    // for every valid name with wrapped == false.
    arcgl::Config clear_off = config;
    clear_off.framebuffer_clear_workaround = arcgl::TriState::Off;
    expect(arcgl::selectDispatchProc("glClearNamedFramebufferfv", genuine_clear_fv, clear_off, wrappers).proc ==
               genuine_clear_fv,
           "clear off returns genuine pointer");
    arcgl::Config safe = config;
    safe.safe_mode = true;
    safe.profiling = true;
    safe.indirect_draw_workaround = true;
    safe.framebuffer_clear_workaround = arcgl::TriState::On;
    const struct {
        const char* name;
        PROC genuine;
    } safe_cases[] = {
        {"glClearNamedFramebufferfv", genuine_clear_fv},
        {"glClearNamedFramebufferiv", genuine_clear_iv},
        {"glClearNamedFramebufferfi", genuine_clear_fi},
        {"glMultiDrawElementsIndirectCountARB", genuine_arb},
        {"glMultiDrawElementsIndirectCount", genuine_core},
        {"wglCreateContext", genuine_create},
        {"wglDeleteContext", genuine_delete},
        {"wglMakeCurrent", genuine_make},
        {"wglCreateContextAttribsARB", genuine_attribs},
        {"wglMakeContextCurrentARB", genuine_mca},
        {"wglMakeContextCurrentEXT", genuine_mce},
        {"glGetString", genuine_other},
    };
    for (const auto& item : safe_cases) {
        const auto selection = arcgl::selectDispatchProc(item.name, item.genuine, safe, wrappers);
        expect(selection.proc == item.genuine && !selection.wrapped, "safe mode returns exact genuine pointer");
    }

    // Lifecycle names wrapped in normal mode with exact wrapper addresses.
    expect(arcgl::selectDispatchProc("wglCreateContext", genuine_create, config, wrappers).proc ==
               wrappers.wgl_create_context,
           "wglCreateContext wrapper selected");
    expect(arcgl::selectDispatchProc("wglDeleteContext", genuine_delete, config, wrappers).proc ==
               wrappers.wgl_delete_context,
           "wglDeleteContext wrapper selected");
    expect(arcgl::selectDispatchProc("wglMakeCurrent", genuine_make, config, wrappers).proc ==
               wrappers.wgl_make_current,
           "wglMakeCurrent wrapper selected");
    expect(arcgl::selectDispatchProc("wglCreateContextAttribsARB", genuine_attribs, config, wrappers).proc ==
               wrappers.wgl_create_context_attribs_arb,
           "wglCreateContextAttribsARB wrapper selected");
    expect(arcgl::selectDispatchProc("wglMakeContextCurrentARB", genuine_mca, config, wrappers).proc ==
               wrappers.wgl_make_context_current_arb,
           "wglMakeContextCurrentARB wrapper selected");
    expect(arcgl::selectDispatchProc("wglMakeContextCurrentEXT", genuine_mce, config, wrappers).proc ==
               wrappers.wgl_make_context_current_ext,
           "wglMakeContextCurrentEXT wrapper selected");
    expect(arcgl::selectDispatchProc("wglGetProcAddress", genuine_other, config, wrappers).proc == genuine_other &&
               !arcgl::selectDispatchProc("wglGetProcAddress", genuine_other, config, wrappers).wrapped,
           "legacy unsupported/unobserved names pass through");

    // Sentinel/invalid/missing genuine pointers normalize to null and never
    // produce a wrapper, in normal or safe mode.
    const PROC invalid_values[] = {
        nullptr,
        reinterpret_cast<PROC>(static_cast<uintptr_t>(1)),
        reinterpret_cast<PROC>(static_cast<uintptr_t>(2)),
        reinterpret_cast<PROC>(static_cast<uintptr_t>(3)),
        reinterpret_cast<PROC>(static_cast<uintptr_t>(-1)),
    };
    for (PROC invalid : invalid_values) {
        const auto a = arcgl::selectDispatchProc("glClearNamedFramebufferfv", invalid, config, wrappers);
        const auto b = arcgl::selectDispatchProc("glMultiDrawElementsIndirectCountARB", invalid, profiling, wrappers);
        const auto c = arcgl::selectDispatchProc("glGetString", invalid, config, wrappers);
        expect(a.proc == nullptr && !a.wrapped, "sentinel clear pointer normalized to null");
        expect(b.proc == nullptr && !b.wrapped, "sentinel indirect pointer normalized to null");
        expect(c.proc == nullptr && !c.wrapped, "sentinel non-wrapped pointer normalized to null");
    }
    expect(arcgl::selectDispatchProc(nullptr, genuine_other, config, wrappers).proc == nullptr,
           "null name returns null");
    expect(arcgl::selectDispatchProc("", genuine_other, config, wrappers).proc == nullptr,
           "empty name returns null");

    // Missing wrapper falls back to the genuine pointer; self-recursive
    // "genuine" pointer equal to the wrapper is rejected rather than published.
    arcgl::DispatchWrappers partial = wrappers;
    partial.clear_named_framebuffer_fv = nullptr;
    const auto fallback =
        arcgl::selectDispatchProc("glClearNamedFramebufferfv", genuine_clear_fv, config, partial);
    expect(fallback.proc == genuine_clear_fv && !fallback.wrapped, "missing wrapper falls back to genuine");
    const auto recursive = arcgl::selectDispatchProc("glClearNamedFramebufferfv",
                                                     wrappers.clear_named_framebuffer_fv, config, wrappers);
    expect(recursive.proc == nullptr && !recursive.wrapped, "wrapper equal to genuine is rejected (no recursion)");
}

void testContextIsolationAndSwitching() {
    FakeWorld world;
    const HGLRC context_a = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x1001));
    const HGLRC context_b = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x1002));
    FakeContext a;
    a.token_base = 0x100000;
    FakeContext b;
    b.token_base = 0x200000;
    b.renderer = "Intel(R) UHD Graphics 770";
    world.contexts[context_a] = a;
    world.contexts[context_b] = b;
    g_fake_world = &world;
    g_fake_current = context_a;

    arcgl::ContextDispatchManager manager(fakeEnvironment());
    const auto table_a1 = manager.acquireCurrentTable();
    expect(table_a1 != nullptr, "context A table built");
    if (table_a1 != nullptr) {
        expect(table_a1->handle == context_a, "table A keyed by context A handle");
        expect(table_a1->generation != 0, "table A has generation");
        expect(table_a1->clear_named_fv == fakeProc(world, context_a, "glClearNamedFramebufferfv"),
               "table A clear fv resolved from context A");
        expect(table_a1->clear_named_iv == fakeProc(world, context_a, "glClearNamedFramebufferiv"),
               "table A clear iv resolved from context A");
        expect(table_a1->clear_named_fi == fakeProc(world, context_a, "glClearNamedFramebufferfi"),
               "table A clear fi resolved from context A");
        expect(table_a1->multi_draw_count_arb == fakeProc(world, context_a, "glMultiDrawElementsIndirectCountARB"),
               "table A ARB count resolved from ARB name");
        expect(table_a1->multi_draw_count_core == fakeProc(world, context_a, "glMultiDrawElementsIndirectCount"),
               "table A core count resolved from core name");
        expect(table_a1->multi_draw_count_arb != table_a1->multi_draw_count_core,
               "table A ARB/core pointers differ");
        expect(reinterpret_cast<void*>(table_a1->clear_driver.is_framebuffer) ==
                   fakeProc(world, context_a, "glIsFramebuffer"),
               "table A clear driver is_framebuffer resolved from context A");
        expect(table_a1->clear_driver.ready, "table A clear driver ready");
        expect(table_a1->hardware.is_arc_b580 && table_a1->hardware.verified_framebuffer_profile,
               "table A hardware classified from context A glGetString");
    }
    const auto table_a_repeat = manager.acquireCurrentTable();
    expect(table_a_repeat.get() == table_a1.get(), "same context returns same immutable table");
    expect(manager.generationForHandle(context_a) == table_a1->generation, "generation stable on cache hit");

    // Switch current context without lifecycle notification: TLS key must
    // detect the HGLRC change and resolve a new table.
    g_fake_current = context_b;
    const auto table_b = manager.acquireCurrentTable();
    expect(table_b != nullptr && table_b->handle == context_b, "context B table built after switch");
    if (table_b != nullptr && table_a1 != nullptr) {
        expect(table_b->generation != table_a1->generation, "context B gets independent generation");
        expect(table_b->clear_named_fv == fakeProc(world, context_b, "glClearNamedFramebufferfv"),
               "table B clear fv resolved from context B");
        expect(table_b->clear_named_fv != table_a1->clear_named_fv,
               "per-context clear fv pointers are deliberately different");
        expect(table_b->multi_draw_count_arb != table_a1->multi_draw_count_arb,
               "per-context ARB pointers are deliberately different");
        expect(reinterpret_cast<void*>(table_b->clear_driver.bind_framebuffer) ==
                   fakeProc(world, context_b, "glBindFramebuffer"),
               "table B driver API resolved from context B");
        expect(!table_b->hardware.verified_framebuffer_profile, "table B hardware classified from context B");
        expect(table_a1->clear_named_fv == fakeProc(world, context_a, "glClearNamedFramebufferfv"),
               "table A snapshot is not overwritten by context B");
        expect(table_a1->hardware.verified_framebuffer_profile,
               "table A hardware snapshot is not overwritten by context B");
    }

    // Switch back to A reuses the published table; observed make-current bumps
    // epoch and revalidates without changing pointer identity.
    g_fake_current = context_a;
    const auto table_a2 = manager.acquireCurrentTable();
    expect(table_a2.get() == table_a1.get(), "switching back reuses context A table");
    const std::uint64_t epoch_before = manager.mutationEpoch();
    manager.makeCurrent(context_a, true);
    expect(manager.mutationEpoch() > epoch_before, "successful makeCurrent bumps mutation epoch");
    const auto table_a3 = manager.acquireCurrentTable();
    expect(table_a3.get() == table_a1.get(), "table reused after observed makeCurrent");

    // Observed destroy invalidates table, generation, hardware cache; handle
    // reuse builds a fresh table with a new generation and new pointers.
    const std::uint64_t old_generation = manager.generationForHandle(context_a);
    manager.contextDestroyed(context_a, true);
    expect(manager.generationForHandle(context_a) == 0, "observed destroy erases generation");
    g_fake_current = nullptr;
    expect(manager.acquireCurrentTable() == nullptr, "no current context returns null table");
    const arcgl::HardwareInfo after_destroy = manager.currentHardwareInfo();
    expect(!after_destroy.detected, "hardware profile invalidated after observed destroy");

    // No-current lookups must not create/poison entries.
    expect(manager.generationForHandle(context_a) == 0, "no-current lookup did not recreate context A");

    FakeContext a_recreated;
    a_recreated.token_base = 0x300000;
    world.contexts[context_a] = a_recreated;
    g_fake_current = context_a;
    manager.contextCreated(context_a);
    const std::uint64_t new_generation = manager.generationForHandle(context_a);
    expect(new_generation != 0 && new_generation != old_generation, "recreated handle gets new generation");
    const auto table_a4 = manager.acquireCurrentTable();
    expect(table_a4 != nullptr && table_a4->handle == context_a, "recreated context table built");
    if (table_a4 != nullptr && table_a1 != nullptr) {
        expect(table_a4->generation == new_generation, "recreated table carries new generation");
        expect(table_a4->clear_named_fv == fakeProc(world, context_a, "glClearNamedFramebufferfv"),
               "recreated context resolves new real pointer");
        expect(table_a4->clear_named_fv != table_a1->clear_named_fv,
               "handle reuse does not reuse stale real pointer");
        expect(reinterpret_cast<void*>(table_a4->clear_driver.bind_framebuffer) ==
                   fakeProc(world, context_a, "glBindFramebuffer"),
               "handle reuse resolves fresh driver API");
        expect(table_a4.get() != table_a1.get(), "recreated context gets distinct table snapshot");
    }

    // Handle reuse even without a prior observed destroy (contextCreated for
    // an already tracked handle) forces a new generation and fresh table.
    FakeContext a_reused;
    a_reused.token_base = 0x400000;
    world.contexts[context_a] = a_reused;
    manager.contextCreated(context_a);
    const std::uint64_t reused_generation = manager.generationForHandle(context_a);
    expect(reused_generation > new_generation, "contextCreated on tracked handle bumps generation");
    const auto table_a5 = manager.acquireCurrentTable();
    expect(table_a5 != nullptr && table_a5->generation == reused_generation,
           "reused handle acquires new generation table");
    if (table_a5 != nullptr && table_a4 != nullptr) {
        expect(table_a5->clear_named_fv == fakeProc(world, context_a, "glClearNamedFramebufferfv"),
               "reused handle resolves fresh real pointer");
        expect(table_a5->clear_named_fv != table_a4->clear_named_fv, "reused handle pointer differs");
    }

    // Unobserved current context with no current lookup first, then valid
    // context: null lookup does not poison, first valid builds table.
    const HGLRC context_c = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x1003));
    FakeContext c;
    c.token_base = 0x500000;
    world.contexts[context_c] = c;
    g_fake_current = nullptr;
    arcgl::ContextDispatchManager fresh_manager(fakeEnvironment());
    expect(fresh_manager.acquireCurrentTable() == nullptr, "fresh manager null without current context");
    expect(fresh_manager.generationForHandle(context_c) == 0, "null lookup records no generation");
    g_fake_current = context_c;
    const auto table_c = fresh_manager.acquireCurrentTable();
    expect(table_c != nullptr && table_c->handle == context_c, "valid lookup after null builds table");
    if (table_c != nullptr) {
        expect(table_c->clear_named_fv == fakeProc(world, context_c, "glClearNamedFramebufferfv"),
               "valid lookup resolved genuine context pointer");
    }

    g_fake_current = nullptr;
    g_fake_world = nullptr;
}

void testFailedLifecycleDoesNotInvalidate() {
    FakeWorld world;
    const HGLRC context = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x1101));
    FakeContext state;
    state.token_base = 0x110000;
    world.contexts[context] = state;
    g_fake_world = &world;
    g_fake_current = context;
    arcgl::ContextDispatchManager manager(fakeEnvironment());

    const auto table = manager.acquireCurrentTable();
    expect(table != nullptr, "failed-lifecycle baseline table built");
    const std::uint64_t epoch_before = manager.mutationEpoch();
    const std::uint64_t generation_before = manager.generationForHandle(context);

    // Failed delete/create/make-current must not invalidate or bump generation.
    manager.contextDestroyed(context, false);
    expect(manager.mutationEpoch() == epoch_before, "failed delete leaves epoch unchanged");
    expect(manager.generationForHandle(context) == generation_before, "failed delete keeps generation");
    expect(manager.acquireCurrentTable().get() == table.get(), "failed delete keeps cached table");

    manager.contextCreated(nullptr);
    expect(manager.mutationEpoch() == epoch_before, "failed create (null) leaves epoch unchanged");
    expect(manager.generationForHandle(context) == generation_before, "failed create keeps generation");

    manager.makeCurrent(context, false);
    expect(manager.mutationEpoch() == epoch_before, "failed makeCurrent leaves epoch unchanged");
    expect(manager.acquireCurrentTable().get() == table.get(), "failed makeCurrent keeps cached table");

    // Successful makeCurrent invalidates thread-local epoch but keeps table.
    manager.makeCurrent(context, true);
    expect(manager.mutationEpoch() > epoch_before, "successful makeCurrent bumps epoch");
    expect(manager.acquireCurrentTable().get() == table.get(), "successful makeCurrent reuses table");
    expect(manager.generationForHandle(context) == generation_before, "makeCurrent keeps generation");

    // Failed delete for unknown handle is a no-op as well.
    g_fake_current = nullptr;
    const std::uint64_t epoch_after = manager.mutationEpoch();
    manager.contextDestroyed(reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x9999)), false);
    expect(manager.mutationEpoch() == epoch_after, "failed delete of unknown handle is no-op");

    g_fake_world = nullptr;
}

void testSentinelAndMissingProcs() {
    FakeWorld world;
    const HGLRC context = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x2101));
    FakeContext state;
    state.token_base = 0x210000;
    state.missing = {"glClearNamedFramebufferfv", "glIsFramebuffer"};
    state.overrides["glClearNamedFramebufferiv"] = 1;
    state.overrides["glClearNamedFramebufferfi"] = 3;
    state.overrides["glMultiDrawElementsIndirectCountARB"] = 2;
    state.overrides["glMultiDrawElementsIndirectCount"] = static_cast<uintptr_t>(-1);
    state.overrides["glBindFramebuffer"] = 0;
    state.overrides["glClearBufferfv"] = 1;
    state.overrides["wglCreateContextAttribsARB"] = 2;
    world.contexts[context] = state;
    g_fake_world = &world;
    g_fake_current = context;

    arcgl::ContextDispatchManager manager(fakeEnvironment());
    const auto table = manager.acquireCurrentTable();
    expect(table != nullptr, "sentinel context table built");
    if (table != nullptr) {
        expect(table->clear_named_fv == nullptr, "missing clear fv stored as null");
        expect(table->clear_named_iv == nullptr, "sentinel 1 clear iv normalized to null");
        expect(table->clear_named_fi == nullptr, "sentinel 3 clear fi normalized to null");
        expect(table->multi_draw_count_arb == nullptr, "sentinel 2 ARB count normalized to null");
        expect(table->multi_draw_count_core == nullptr, "sentinel -1 core count normalized to null");
        expect(table->wgl_create_context_attribs_arb == nullptr,
               "sentinel 2 lifecycle extension normalized to null");
        expect(table->clear_driver.is_framebuffer == nullptr, "missing is_framebuffer stored as null");
        expect(table->clear_driver.bind_framebuffer == nullptr, "sentinel 0 bind framebuffer normalized to null");
        expect(table->clear_driver.clear_buffer_fv == nullptr, "sentinel 1 clear buffer normalized to null");
        expect(!table->clear_driver.ready, "clear driver not ready when any required helper missing");
        expect(reinterpret_cast<void*>(table->clear_driver.get_integerv) ==
                   fakeProc(world, context, "glGetIntegerv"),
               "valid driver helper still resolved");
        expect(table->hardware.verified_framebuffer_profile, "hardware probe still works with partially missing GL");
    }

    // Sentinel/missing glGetString yields empty hardware profile without
    // failing table construction or poisoning the context.
    const HGLRC context_no_string = reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x2102));
    FakeContext no_string;
    no_string.token_base = 0x220000;
    no_string.overrides["glGetString"] = 1;
    world.contexts[context_no_string] = no_string;
    g_fake_current = context_no_string;
    const auto table_no_string = manager.acquireCurrentTable();
    expect(table_no_string != nullptr, "context with sentinel glGetString still gets table");
    if (table_no_string != nullptr) {
        expect(!table_no_string->hardware.detected, "sentinel glGetString yields undetected hardware");
        expect(table_no_string->clear_named_fv == fakeProc(world, context_no_string, "glClearNamedFramebufferfv"),
               "table still resolves GL pointers when hardware probe fails");
    }

    g_fake_current = nullptr;
    g_fake_world = nullptr;
}

struct ThreadProbe {
    arcgl::ContextDispatchManager* manager = nullptr;
    const FakeWorld* world = nullptr;
    HGLRC handle = nullptr;
    bool ok = true;
};

DWORD WINAPI threadProbeMain(LPVOID parameter) {
    ThreadProbe* probe = static_cast<ThreadProbe*>(parameter);
    g_fake_current = probe->handle;
    const auto* expected = reinterpret_cast<const void*>(
        probe->world->tokenFor(probe->handle, "glClearNamedFramebufferfv"));
    std::shared_ptr<const arcgl::ContextDispatchTable> first;
    for (int i = 0; i < 100; ++i) {
        const auto table = probe->manager->acquireCurrentTable();
        if (!table || table->handle != probe->handle || table->clear_named_fv != expected) {
            probe->ok = false;
            break;
        }
        if (i == 0) first = table;
        else if (table.get() != first.get()) probe->ok = false;
        if (table && table->multi_draw_count_arb !=
                         reinterpret_cast<const void*>(
                             probe->world->tokenFor(probe->handle, "glMultiDrawElementsIndirectCountARB"))) {
            probe->ok = false;
        }
    }
    g_fake_current = nullptr;
    if (probe->manager->acquireCurrentTable() != nullptr) probe->ok = false;
    return 0;
}

void testConcurrentIndependentContexts() {
    FakeWorld world;
    const HGLRC handles[] = {
        reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x3101)),
        reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x3102)),
        reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x3103)),
        reinterpret_cast<HGLRC>(static_cast<uintptr_t>(0x3104)),
    };
    uintptr_t base = 0x310000;
    for (HGLRC handle : handles) {
        FakeContext state;
        state.token_base = base;
        if (handle == handles[1]) {
            state.renderer = "Intel(R) UHD Graphics 770";
        }
        world.contexts[handle] = state;
        base += 0x10000;
    }
    g_fake_world = &world;
    g_fake_current = nullptr;
    arcgl::ContextDispatchManager manager(fakeEnvironment());

    ThreadProbe probes[4];
    HANDLE threads[4]{};
    for (int i = 0; i < 4; ++i) {
        probes[i].manager = &manager;
        probes[i].world = &world;
        probes[i].handle = handles[i];
        threads[i] = CreateThread(nullptr, 0, &threadProbeMain, &probes[i], 0, nullptr);
        expect(threads[i] != nullptr, "worker thread created");
    }
    WaitForMultipleObjects(4, threads, TRUE, 15000);
    for (int i = 0; i < 4; ++i) {
        if (threads[i] != nullptr) CloseHandle(threads[i]);
        expect(probes[i].ok, "concurrent thread saw only its own context dispatch pointers");
        expect(manager.generationForHandle(handles[i]) != 0, "concurrent context generation recorded");
    }
    g_fake_world = nullptr;
}

}  // namespace

int main() {
    testConfigDefaults();
    testConfigParsing();
    testDriverBuildParsing();
    testHardwareClassification();
    testClearPolicy();
    testDispatchPolicySelection();
    testContextIsolationAndSwitching();
    testFailedLifecycleDoesNotInvalidate();
    testSentinelAndMissingProcs();
    testConcurrentIndependentContexts();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d unit test failure(s)\n", g_failures);
        return 1;
    }
    std::printf("arcgl_unit_tests: PASS\n");
    return 0;
}
