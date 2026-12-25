# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba
#
# Builds libghostty-vt (static) with `zig build` from the pinned source
# tarball and exposes it as the imported target ghostty::vt.
#
#   MATUTE_GHOSTTY_SRC   unpacked libghostty-vt source tarball (flake input).
#                        Unset: both tarballs are downloaded into the build
#                        tree (pinned SHA256), for builds outside Nix.
#   MATUTE_GHOSTTY_DEPS  unpacked dependency tarball, passed to --system so
#                        Zig never downloads anything (flake input)
#   MATUTE_GHOSTTY_CPU   Zig -Dcpu value (native for dev, baseline for packages)
#   MATUTE_GHOSTTY_PREFIX  install prefix of an already built libghostty-vt
#                        (lib/libghostty-vt.a + include/). Set: nothing is
#                        built here and Zig isn't needed. The Nix package uses
#                        it, so the library is its own derivation and isn't
#                        rebuilt with every Matute change.
#
# Pinned version: libghostty-vt 1.0.2 (tag vt-1.0.2), requires Zig 0.17.x.
# Keep in sync with flake.nix (and dist/arch/PKGBUILD).

set(GHOSTTY_VT_VERSION "1.0.2")
set(GHOSTTY_VT_SRC_SHA256 "1dcafa8a3357f3a6bbf4f2696e61de611400c5469518716793dfffd35f008b3e")
set(GHOSTTY_VT_DEPS_SHA256 "c56156dbea82fdf71f13bf0d704cdf4393b6a04208d7f9691e0d7f60c7f9ca4d")
set(ghostty_url_base "https://release.files.ghostty.org/libghostty-vt/${GHOSTTY_VT_VERSION}")
set(MATUTE_GHOSTTY_PREFIX "" CACHE PATH "Prefix of a prebuilt libghostty-vt (empty: build it with Zig)")

# Defines the imported target ghostty::vt for the static library under prefix.
function(matute_import_ghostty_vt prefix)
    add_library(ghostty_vt STATIC IMPORTED GLOBAL)

    set_target_properties(ghostty_vt PROPERTIES
        IMPORTED_LOCATION "${prefix}/lib/libghostty-vt.a"
        INTERFACE_INCLUDE_DIRECTORIES "${prefix}/include"
        INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${prefix}/include"
        INTERFACE_COMPILE_DEFINITIONS "GHOSTTY_STATIC"
    )

    add_library(ghostty::vt ALIAS ghostty_vt)
endfunction()

if(MATUTE_GHOSTTY_PREFIX)
    set(prebuilt_pc "${MATUTE_GHOSTTY_PREFIX}/lib/pkgconfig/libghostty-vt-static.pc")

    if(NOT EXISTS "${MATUTE_GHOSTTY_PREFIX}/lib/libghostty-vt.a" OR NOT EXISTS "${prebuilt_pc}")
        message(FATAL_ERROR
            "MATUTE_GHOSTTY_PREFIX must point to an installed libghostty-vt ${GHOSTTY_VT_VERSION} "
            "(`zig build --prefix`), or be empty to build it here.")
    endif()

    # The pkg-config file is the only place an installed copy states its version.
    file(STRINGS "${prebuilt_pc}" prebuilt_version REGEX "^Version: ")

    if(NOT prebuilt_version STREQUAL "Version: ${GHOSTTY_VT_VERSION}")
        message(FATAL_ERROR "Expected libghostty-vt ${GHOSTTY_VT_VERSION}, found \"${prebuilt_version}\" in ${prebuilt_pc}")
    endif()

    matute_import_ghostty_vt("${MATUTE_GHOSTTY_PREFIX}")
    return()
endif()

set(MATUTE_GHOSTTY_SRC "$ENV{MATUTE_GHOSTTY_SRC}" CACHE PATH "libghostty-vt source directory (empty: download)")
set(MATUTE_GHOSTTY_DEPS "$ENV{MATUTE_GHOSTTY_DEPS}" CACHE PATH "libghostty-vt Zig dependency directory")
set(MATUTE_GHOSTTY_CPU "native" CACHE STRING "Zig -Dcpu for libghostty-vt")
set(ghostty_src "${MATUTE_GHOSTTY_SRC}")
set(ghostty_deps "${MATUTE_GHOSTTY_DEPS}")

if(NOT ghostty_src)
    matute_fetch_archive(libghostty-vt
        "${ghostty_url_base}/libghostty-vt-${GHOSTTY_VT_VERSION}.tar.gz"
        ${GHOSTTY_VT_SRC_SHA256}
        "libghostty-vt-${GHOSTTY_VT_VERSION}"
        ghostty_src
    )

    matute_fetch_archive(libghostty-vt-deps
        "${ghostty_url_base}/libghostty-vt-${GHOSTTY_VT_VERSION}-deps.tar.gz"
        ${GHOSTTY_VT_DEPS_SHA256}
        "libghostty-vt-${GHOSTTY_VT_VERSION}-deps"
        ghostty_deps
    )
endif()

if(NOT EXISTS "${ghostty_src}/LIB_VERSION")
    message(FATAL_ERROR
        "MATUTE_GHOSTTY_SRC must point to an unpacked libghostty-vt ${GHOSTTY_VT_VERSION} "
        "source tarball, or be empty to download it.")
endif()

file(STRINGS "${ghostty_src}/LIB_VERSION" found_version LIMIT_COUNT 1)

if(NOT found_version STREQUAL GHOSTTY_VT_VERSION)
    message(FATAL_ERROR "Expected libghostty-vt ${GHOSTTY_VT_VERSION}, found ${found_version}")
endif()

find_program(ZIG_EXECUTABLE zig REQUIRED)

# libghostty-vt only builds with its own Zig minor version; say so up front
# instead of failing deep inside `zig build`.
execute_process(
    COMMAND ${ZIG_EXECUTABLE} version
    OUTPUT_VARIABLE zig_version
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

if(NOT zig_version MATCHES "^0\\.17\\.")
    message(FATAL_ERROR
        "libghostty-vt ${GHOSTTY_VT_VERSION} needs Zig 0.17.x, but ${ZIG_EXECUTABLE} is ${zig_version}. "
        "Get it from https://ziglang.org/download/ and pass -DZIG_EXECUTABLE=/path/to/zig.")
endif()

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
    CONTENT "${ghostty_src}\n${ghostty_deps}\n${zig_optimize}\n${MATUTE_GHOSTTY_CPU}\n"
)

set(system_args "")

if(ghostty_deps)
    set(system_args --system "${ghostty_deps}")
endif()

# The Nix store copy is read-only and Zig 0.17 writes a zig-pkg/ directory
# into the build root, so build from a writable copy. The global cache must be
# a fresh directory when using --system (see PACKAGING-LIBGHOSTTY.md).
add_custom_command(
    OUTPUT "${static_lib}"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${work_dir}" "${prefix}" "${CMAKE_CURRENT_BINARY_DIR}/zig-cache"
    COMMAND cp -r --no-preserve=mode "${ghostty_src}" "${work_dir}"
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

matute_import_ghostty_vt("${prefix}")
add_dependencies(ghostty_vt ghostty_vt_build)
