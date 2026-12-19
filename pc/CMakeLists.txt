# SPDX-License-Identifier: GPL-2.0-or-later
# PC reference build: PS4 Core, unmodified, plus our functions. Use pc/build.sh.
cmake_minimum_required(VERSION 3.24)
project(victory_nx_pc LANGUAGES C CXX)
if (NOT WIN32)
    message(FATAL_ERROR "Por enquanto so a compilacao no Windows (MSYS2 CLANG64) esta pronta.")
endif()

# The core leaves the Windows resource files to each port and names them relative to its own folder.
# CMake also looks in the build folder, so ours are generated there and the submodule stays clean.
set(RC ${CMAKE_CURRENT_BINARY_DIR}/packaging/windows)
set(MANIFEST "")
configure_file(windows.rc.in ${RC}/tlg-gpu-capabilities.rc @ONLY)
configure_file(windows.rc.in ${RC}/play.rc @ONLY)
get_filename_component(MANIFEST_FILE ../external/ps4_core/port/packaging/windows/tlg-probe.manifest ABSOLUTE)
set(MANIFEST "1 24 \"${MANIFEST_FILE}\"")
configure_file(windows.rc.in ${RC}/tlg-probe.rc @ONLY)
add_subdirectory(../external/ps4_core/port/gpu core)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(CORE ${ROOT}/external/ps4_core/port)
set(VICTORY ${CMAKE_CURRENT_SOURCE_DIR}/core_hooks.c ${ROOT}/src/event_flag.c ${ROOT}/src/offline_services.c
    ${ROOT}/src/victory_imports.c)
target_sources(tlg-probe PRIVATE ${VICTORY})

# Links the same runtime as tlg-probe and checks that every import of the game has an answer.
file(GLOB RUNTIME CONFIGURE_DEPENDS ${CORE}/src/runtime*.c)
add_executable(all-imports-test EXCLUDE_FROM_ALL ${ROOT}/tests/test_all_imports.c ${RUNTIME} ${CORE}/src/compat_win.c
    ${VICTORY})
set_target_properties(all-imports-test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
target_compile_options(all-imports-test PRIVATE -Wall -Wextra -Werror)
target_include_directories(all-imports-test PRIVATE ${CORE} ${CORE}/src)
get_target_property(PROBE_LIBRARIES tlg-probe LINK_LIBRARIES)
list(FILTER PROBE_LIBRARIES EXCLUDE REGEX "PkgConfig::")
find_package(PkgConfig REQUIRED)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
target_link_libraries(all-imports-test PRIVATE ${PROBE_LIBRARIES} PkgConfig::FREETYPE)

# PS4 Core adapts two of its renderer tests to Windows; the others get the same treatment here.
# The runtime stubs need the loader's jump buffer; the tests themselves take it from the GPU library.
set(STUBS ${CORE}/tests/test_gpu_runtime_stubs.cpp)
set_source_files_properties(${STUBS} TARGET_DIRECTORY tlggpu PROPERTIES
    COMPILE_DEFINITIONS "sigjmp_buf=tlg_jmp_buf" COMPILE_OPTIONS "-include;${CORE}/src/compat_win.h")
foreach(test motion-shader-test wave64-ballot-test loop-budget-test recompiler-fixes-test scene-resolution-test
        taa-shader-test postfx-test camera-motion-test)
    target_sources(${test} PRIVATE ${CORE}/src/compat_win.c)
    target_compile_options(${test} PRIVATE "SHELL:-include ${CORE}/gpu/shim/tlg_win_compat.h")
    target_link_libraries(${test} PRIVATE onecore)
endforeach()
foreach(test recompiler-fixes-test tsc-clock-test upscaler-support-test isa-stub-test)
    target_compile_options(${test} PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/test_compat.h")
endforeach()
foreach(test scene-resolution-test taa-shader-test postfx-test camera-motion-test)
    target_compile_options(${test} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/test_vulkan_compat.h>")
endforeach()
