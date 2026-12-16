cmake_minimum_required(VERSION 3.25)

project(ArcGL VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "ArcGL targets Windows x64 only (WGL/opengl32 loader).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ARCGL_ALLOW_NON_MSVC_DIAGNOSTIC
       "Allow MinGW GCC for local diagnostic builds only; release artifacts require MSVC" OFF)
option(ARCGL_BUILD_TESTS "Build ArcGL tests" ON)
option(ARCGL_BUILD_BENCHMARKS "Build ArcGL native probes and benchmarks" ON)

if(NOT MSVC AND NOT ARCGL_ALLOW_NON_MSVC_DIAGNOSTIC)
    message(FATAL_ERROR
        "MSVC is required for ArcGL builds. Install Visual Studio 2022 Build Tools + Windows SDK, "
        "or pass -DARCGL_ALLOW_NON_MSVC_DIAGNOSTIC=ON for local diagnostic-only builds.")
endif()
if(NOT MSVC)
    message(WARNING "Non-MSVC diagnostic build enabled; artifacts are NOT release-validated.")
endif()

function(arcgl_apply_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wno-cast-function-type)
        target_compile_definitions(${target} PRIVATE NOMINMAX UNICODE _UNICODE)
    endif()
endfunction()

add_library(arcgl_gl SHARED
    src/shaders/visibility.cpp
    src/core/config.cpp
    src/core/logger.cpp
    src/core/runtime.cpp
    src/loader/system_opengl.cpp
    src/hardware/profile.cpp
    src/hardware/hardware.cpp
    src/profiling/profiler.cpp
    src/compatibility/clear_policy.cpp
    src/compatibility/framebuffer_clear.cpp
    src/draw/indirect.cpp
    src/interception/context_dispatch.cpp
    src/interception/dispatch_policy.cpp
    src/interception/dispatch.cpp
    src/wgl/wgl_exports.cpp
)
target_include_directories(arcgl_gl PRIVATE src)
arcgl_apply_warnings(arcgl_gl)
if(MSVC)
    # MSVC cannot redeclare SDK WGL imports with dllexport; export aliases from a .def file.
    target_sources(arcgl_gl PRIVATE src/wgl/arcgl_gl.def)
endif()
target_link_libraries(arcgl_gl PRIVATE gdi32 user32 crypt32)
set_target_properties(arcgl_gl PROPERTIES PREFIX "" OUTPUT_NAME "arcgl_gl")
source_group("src" FILES
    src/core/config.cpp src/core/logger.cpp src/core/runtime.cpp
    src/loader/system_opengl.cpp src/hardware/profile.cpp src/hardware/hardware.cpp
    src/profiling/profiler.cpp src/compatibility/framebuffer_clear.cpp
    src/draw/indirect.cpp src/interception/context_dispatch.cpp
    src/interception/dispatch_policy.cpp src/interception/dispatch.cpp
    src/wgl/wgl_exports.cpp)

if(ARCGL_BUILD_BENCHMARKS)
    add_executable(arcgl_probe_dsa_clear benchmarks/probe_dsa_clear.cpp)
    target_include_directories(arcgl_probe_dsa_clear PRIVATE src)
    arcgl_apply_warnings(arcgl_probe_dsa_clear)
    target_link_libraries(arcgl_probe_dsa_clear PRIVATE opengl32 gdi32 user32)

    add_executable(arcgl_probe_dsa_semantics benchmarks/probe_dsa_semantics.cpp)
    target_include_directories(arcgl_probe_dsa_semantics PRIVATE src)
    arcgl_apply_warnings(arcgl_probe_dsa_semantics)
    target_link_libraries(arcgl_probe_dsa_semantics PRIVATE opengl32 gdi32 user32)

    add_executable(arcgl_microbench benchmarks/microbench_gl.cpp)
    arcgl_apply_warnings(arcgl_microbench)
    target_link_libraries(arcgl_microbench PRIVATE opengl32 gdi32 user32)
endif()

if(ARCGL_BUILD_TESTS)
    enable_testing()

    add_executable(arcgl_unit_tests
        tests/unit_tests.cpp
        src/core/config.cpp
        src/core/logger.cpp
        src/hardware/profile.cpp
        src/compatibility/clear_policy.cpp
        src/interception/context_dispatch.cpp
        src/interception/dispatch_policy.cpp
    )
    target_include_directories(arcgl_unit_tests PRIVATE src)
    arcgl_apply_warnings(arcgl_unit_tests)
    target_link_libraries(arcgl_unit_tests PRIVATE kernel32)
    add_test(NAME arcgl_unit_tests COMMAND arcgl_unit_tests)

    add_executable(arcgl_proxy_selftest tests/proxy_selftest.cpp)
    target_include_directories(arcgl_proxy_selftest PRIVATE src)
    arcgl_apply_warnings(arcgl_proxy_selftest)
    target_link_libraries(arcgl_proxy_selftest PRIVATE opengl32 gdi32 user32)
    add_dependencies(arcgl_proxy_selftest arcgl_gl)
    add_test(NAME arcgl_proxy_selftest COMMAND arcgl_proxy_selftest)
    set_tests_properties(arcgl_proxy_selftest PROPERTIES
        ENVIRONMENT "ARCGL_CONFIG=;ARCGL_LOG_FILE=off;ARCGL_FRAMEBUFFER_CLEAR_WORKAROUND=on"
        LABELS "hardware;gl"
        SKIP_RETURN_CODE 77)
    add_test(NAME arcgl_proxy_selftest_safe_mode COMMAND arcgl_proxy_selftest --safe-mode)
    set_tests_properties(arcgl_proxy_selftest_safe_mode PROPERTIES
        ENVIRONMENT "ARCGL_CONFIG=;ARCGL_LOG_FILE=off;ARCGL_SAFE_MODE=1"
        LABELS "hardware;gl"
        SKIP_RETURN_CODE 77)
    add_executable(arcgl_clear_semantics_selftest tests/clear_semantics_selftest.cpp)
    target_include_directories(arcgl_clear_semantics_selftest PRIVATE src)
    arcgl_apply_warnings(arcgl_clear_semantics_selftest)
    target_link_libraries(arcgl_clear_semantics_selftest PRIVATE opengl32 gdi32 user32)
    add_dependencies(arcgl_clear_semantics_selftest arcgl_gl)
    add_test(NAME arcgl_clear_semantics_selftest COMMAND arcgl_clear_semantics_selftest)
    set_tests_properties(arcgl_clear_semantics_selftest PROPERTIES
        ENVIRONMENT "ARCGL_CONFIG=;ARCGL_LOG_FILE=off;ARCGL_FRAMEBUFFER_CLEAR_WORKAROUND=on"
        LABELS "hardware;gl"
        SKIP_RETURN_CODE 77)
    add_test(NAME arcgl_clear_semantics_safe_mode COMMAND arcgl_clear_semantics_selftest --safe-mode)
    set_tests_properties(arcgl_clear_semantics_safe_mode PROPERTIES
        ENVIRONMENT "ARCGL_CONFIG=;ARCGL_LOG_FILE=off;ARCGL_SAFE_MODE=1"
        LABELS "hardware;gl"
        SKIP_RETURN_CODE 77)
    add_test(NAME arcgl_clear_semantics_auto_scope COMMAND arcgl_clear_semantics_selftest --auto-scope)
    set_tests_properties(arcgl_clear_semantics_auto_scope PROPERTIES
        ENVIRONMENT "ARCGL_CONFIG=;ARCGL_LOG_FILE=off;ARCGL_FRAMEBUFFER_CLEAR_WORKAROUND=auto"
        LABELS "hardware;gl"
        SKIP_RETURN_CODE 77)
    if(TARGET arcgl_probe_dsa_semantics)
        add_test(NAME arcgl_probe_dsa_semantics COMMAND arcgl_probe_dsa_semantics)
        set_tests_properties(arcgl_probe_dsa_semantics PROPERTIES
            LABELS "hardware;gl"
            SKIP_RETURN_CODE 77)
    endif()
endif()
