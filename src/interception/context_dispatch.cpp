#include "interception/context_dispatch.h"

#include <mutex>
#include <set>
#include <string>
#include <utility>

#include "core/logger.h"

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

struct ThreadCache {
    std::uint64_t manager_id = 0;
    HGLRC handle = nullptr;
    std::uint64_t epoch = 0;
    std::shared_ptr<const ContextDispatchTable> table;
};

thread_local ThreadCache tls_cache;
std::atomic<std::uint64_t> next_manager_id{1};

}  // namespace

ContextDispatchManager::ContextDispatchManager(ContextDispatchEnvironment environment)
    : environment_(environment),
      instance_id_(next_manager_id.fetch_add(1, std::memory_order_relaxed)) {}

void* ContextDispatchManager::resolveChecked(const char* name) const {
    if (environment_.resolve_proc == nullptr || name == nullptr || name[0] == '\0') {
        return nullptr;
    }
    const PROC proc = environment_.resolve_proc(name);
    if (isInvalidProc(proc)) return nullptr;
    return reinterpret_cast<void*>(proc);
}

HardwareInfo ContextDispatchManager::probeHardware() const {
    HardwareInfo hardware;
    if (environment_.resolve_proc == nullptr) return hardware;
    const PROC get_string = environment_.resolve_proc("glGetString");
    if (isInvalidProc(get_string)) return hardware;
    const std::string vendor = copyGlString(get_string, kGlVendor);
    const std::string renderer = copyGlString(get_string, kGlRenderer);
    const std::string version = copyGlString(get_string, kGlVersion);
    if (vendor.empty() && renderer.empty() && version.empty()) return hardware;
    hardware = classifyHardware(vendor, renderer, version);
    if (hardware.detected) logProfileOnce(hardware);
    return hardware;
}

std::shared_ptr<const ContextDispatchTable> ContextDispatchManager::buildTableLocked(
    HGLRC handle, std::uint64_t generation) {
    auto table = std::make_shared<ContextDispatchTable>();
    table->handle = handle;
    table->generation = generation;
    table->hardware = probeHardware();

    table->shader_source = resolveChecked("glShaderSource");
    table->clear_named_fv = resolveChecked("glClearNamedFramebufferfv");
    table->clear_named_iv = resolveChecked("glClearNamedFramebufferiv");
    table->clear_named_fi = resolveChecked("glClearNamedFramebufferfi");

    table->multi_draw_count_arb = resolveChecked("glMultiDrawElementsIndirectCountARB");
    table->multi_draw_count_core = resolveChecked("glMultiDrawElementsIndirectCount");

    table->wgl_create_context_attribs_arb = resolveChecked("wglCreateContextAttribsARB");
    table->wgl_make_context_current_arb = resolveChecked("wglMakeContextCurrentARB");
    table->wgl_make_context_current_ext = resolveChecked("wglMakeContextCurrentEXT");

    ClearDriverApi& driver = table->clear_driver;
    driver.is_framebuffer = reinterpret_cast<PfnIsFramebuffer>(resolveChecked("glIsFramebuffer"));
    driver.get_integerv = reinterpret_cast<PfnGetIntegerv>(resolveChecked("glGetIntegerv"));
    driver.bind_framebuffer = reinterpret_cast<PfnBindFramebuffer>(resolveChecked("glBindFramebuffer"));
    driver.clear_buffer_fv = reinterpret_cast<PfnClearBufferfv>(resolveChecked("glClearBufferfv"));
    driver.clear_buffer_iv = reinterpret_cast<PfnClearBufferiv>(resolveChecked("glClearBufferiv"));
    driver.clear_buffer_fi = reinterpret_cast<PfnClearBufferfi>(resolveChecked("glClearBufferfi"));
    driver.check_named_framebuffer_status = reinterpret_cast<PfnCheckNamedFramebufferStatus>(
        resolveChecked("glCheckNamedFramebufferStatus"));
    driver.ready = driver.is_framebuffer != nullptr && driver.get_integerv != nullptr &&
                   driver.bind_framebuffer != nullptr && driver.clear_buffer_fv != nullptr;
    return table;
}

std::shared_ptr<const ContextDispatchTable> ContextDispatchManager::acquireCurrentTable() {
    HGLRC handle = nullptr;
    if (environment_.get_current_context != nullptr) {
        handle = environment_.get_current_context();
    }
    if (handle == nullptr) {
        // No current context: never create or poison a context entry. Drop the
        // thread-local snapshot so a stale table is not retained across a
        // context release.
        if (tls_cache.manager_id == instance_id_) {
            tls_cache.manager_id = 0;
            tls_cache.handle = nullptr;
            tls_cache.epoch = 0;
            tls_cache.table.reset();
        }
        return nullptr;
    }

    const std::uint64_t epoch_before = epoch_.load(std::memory_order_acquire);
    if (tls_cache.manager_id == instance_id_ && tls_cache.handle == handle &&
        tls_cache.epoch == epoch_before && tls_cache.table != nullptr) {
        return tls_cache.table;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tables_.find(handle);
    if (it == tables_.end()) {
        auto gen_it = generations_.find(handle);
        std::uint64_t generation;
        if (gen_it == generations_.end()) {
            generation = ++next_generation_;
            generations_.emplace(handle, generation);
        } else {
            generation = gen_it->second;
        }
        auto built = buildTableLocked(handle, generation);
        it = tables_.emplace(handle, std::move(built)).first;
    }
    std::shared_ptr<const ContextDispatchTable> table = it->second;
    tls_cache.manager_id = instance_id_;
    tls_cache.handle = handle;
    tls_cache.epoch = epoch_.load(std::memory_order_acquire);
    tls_cache.table = table;
    return table;
}

HardwareInfo ContextDispatchManager::currentHardwareInfo() {
    const auto table = acquireCurrentTable();
    return table ? table->hardware : HardwareInfo{};
}

void ContextDispatchManager::contextCreated(HGLRC hglrc) {
    if (hglrc == nullptr) return;
    std::lock_guard<std::mutex> lock(mutex_);
    // If the handle value was unexpectedly reused without an observed delete,
    // invalidate any old table and allocate a fresh generation.
    tables_.erase(hglrc);
    generations_[hglrc] = ++next_generation_;
    epoch_.fetch_add(1, std::memory_order_acq_rel);
}

void ContextDispatchManager::contextDestroyed(HGLRC hglrc, bool succeeded) {
    if (!succeeded) return;
    std::lock_guard<std::mutex> lock(mutex_);
    tables_.erase(hglrc);
    generations_.erase(hglrc);
    epoch_.fetch_add(1, std::memory_order_acq_rel);
}

void ContextDispatchManager::makeCurrent(HGLRC hglrc, bool succeeded) {
    (void)hglrc;
    if (!succeeded) return;
    std::lock_guard<std::mutex> lock(mutex_);
    // A successful transition invalidates thread-local snapshots so every
    // thread revalidates its current handle instead of reusing old pointers.
    epoch_.fetch_add(1, std::memory_order_acq_rel);
}

std::uint64_t ContextDispatchManager::generationForHandle(HGLRC hglrc) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = generations_.find(hglrc);
    return it == generations_.end() ? 0 : it->second;
}

}  // namespace arcgl
