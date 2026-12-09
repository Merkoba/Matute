# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba
#
# Builds libghostty-vt (static) with `zig build` from the pinned source
# tarball and exposes it as the imported target ghostty::vt.
#
#   MATUTE_GHOSTTY_SRC   unpacked libghostty-vt source tarball (flake input)
#   MATUTE_GHOSTTY_DEPS  unpacked dependency tarball, passed to --system so
#                        Zig never downloads anything (flake input)
#   MATUTE_GHOSTTY_CPU   Zig -Dcpu value (native for dev, baseline for packages)
#
# Pinned version: libghostty-vt 1.0.2 (tag vt-1.0.2), requires Zig 0.17.x.
# Keep in sync with flake.nix.

set(GHOSTTY_VT_VERSION "1.0.2")

set(MATUTE_GHOSTTY_SRC "$ENV{MATUTE_GHOSTTY_SRC}" CACHE PATH "libghostty-vt source directory")
set(MATUTE_GHOSTTY_DEPS "$ENV{MATUTE_GHOSTTY_DEPS}" CACHE PATH "libghostty-vt Zig dependency directory")
set(MATUTE_GHOSTTY_CPU "native" CACHE STRING "Zig -Dcpu for libghostty-vt")

if(NOT MATUTE_GHOSTTY_SRC OR NOT EXISTS "${MATUTE_GHOSTTY_SRC}/LIB_VERSION")
    message(FATAL_ERROR
        "MATUTE_GHOSTTY_SRC must point to an unpacked libghostty-vt ${GHOSTTY_VT_VERSION} "
        "source tarball (run inside `nix develop`, which sets it).")
endif()

file(STRINGS "${MATUTE_GHOSTTY_SRC}/LIB_VERSION" found_version LIMIT_COUNT 1)

if(NOT found_version STREQUAL GHOSTTY_VT_VERSION)
    message(FATAL_ERROR "Expected libghostty-vt ${GHOSTTY_VT_VERSION}, found ${found_version}")
endif()

find_program(ZIG_EXECUTABLE zig REQUIRED)

# Zig's own safety checks stay on in debug builds (ReleaseSafe); Zig's Debug
# mode is far too slow to cat large files through.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(zig_optimize "ReleaseSafe")
else()
    set(zig_optimize "ReleaseFast")
endif()

set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/src")
set(prefix "${CMAKE_CURRENT_BINARY_DIR}/install")
set(static_lib "${prefix}/lib/libghostty-vt.a")
set(stamp "${CMAKE_CURRENT_BINARY_DIR}/inputs.stamp")

# Rebuild whenever the source, deps, optimize mode or CPU change.
file(CONFIGURE
    OUTPUT "${stamp}"
    CONTENT "${MATUTE_GHOSTTY_SRC}\n${MATUTE_GHOSTTY_DEPS}\n${zig_optimize}\n${MATUTE_GHOSTTY_CPU}\n"
)

set(system_args "")

if(MATUTE_GHOSTTY_DEPS)
    set(system_args --system "${MATUTE_GHOSTTY_DEPS}")
endif()

# The Nix store copy is read-only and Zig 0.17 writes a zig-pkg/ directory
# into the build root, so build from a writable copy. The global cache must be
# a fresh directory when using --system (see PACKAGING-LIBGHOSTTY.md).
add_custom_command(
    OUTPUT "${static_lib}"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${work_dir}" "${prefix}" "${CMAKE_CURRENT_BINARY_DIR}/zig-cache"
    COMMAND cp -r --no-preserve=mode "${MATUTE_GHOSTTY_SRC}" "${work_dir}"
    COMMAND ${CMAKE_COMMAND} -E chdir "${work_dir}" ${CMAKE_COMMAND} -E env
        "ZIG_GLOBAL_CACHE_DIR=${CMAKE_CURRENT_BINARY_DIR}/zig-cache"
        "ZIG_LOCAL_CACHE_DIR=${CMAKE_CURRENT_BINARY_DIR}/zig-cache/local"
        ${ZIG_EXECUTABLE} build
            --prefix "${prefix}"
            ${system_args}
            -Doptimize=${zig_optimize}
            -Dcpu=${MATUTE_GHOSTTY_CPU}
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${stamp}"
    COMMENT "Building libghostty-vt ${GHOSTTY_VT_VERSION} with zig (${zig_optimize}, takes a few minutes the first time)"
    USES_TERMINAL
    VERBATIM
)

add_custom_target(ghostty_vt_build DEPENDS "${static_lib}")

# The include directory must exist at configure time for the imported target.
file(MAKE_DIRECTORY "${prefix}/include")

add_library(ghostty_vt STATIC IMPORTED GLOBAL)

set_target_properties(ghostty_vt PROPERTIES
    IMPORTED_LOCATION "${static_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${prefix}/include"
    INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${prefix}/include"
    INTERFACE_COMPILE_DEFINITIONS "GHOSTTY_STATIC"
)

add_dependencies(ghostty_vt ghostty_vt_build)
add_library(ghostty::vt ALIAS ghostty_vt)
