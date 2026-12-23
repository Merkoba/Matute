# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

cmake_minimum_required(VERSION 3.28)

# The application version is defined here and nowhere else.
project(matute VERSION 2.7.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(MATUTE_SANITIZE_DEFAULT ON)
else()
    set(MATUTE_SANITIZE_DEFAULT OFF)
endif()

option(MATUTE_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" ${MATUTE_SANITIZE_DEFAULT})
option(MATUTE_BUILD_TESTS "Build the test suite" ON)
option(MATUTE_BUILD_GUI "Build the matute GUI" ON)
option(MATUTE_BUILD_WEB "Build matute-web, the web client's server (off: no network code is built, and the web client is hidden)" ON)
option(MATUTE_BUILD_FUZZERS "Build libFuzzer targets (requires clang)" OFF)
option(MATUTE_WERROR "Treat compiler warnings as errors (packagers building with other compilers may turn this off)" ON)
set(MATUTE_BUILD_COMMIT "" CACHE STRING "Build commit shown in About (empty: ask git at build time)")

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Network)

if(MATUTE_BUILD_WEB)
    find_package(Qt6 6.8 REQUIRED COMPONENTS WebSockets)
endif()

# Fuzz builds are Debug (asserts on) but want speed: -O1 is libFuzzer's
# recommended level. Set before any of our targets so the code under test
# gets it too, not just the harnesses.
if(MATUTE_BUILD_FUZZERS)
    add_compile_options(-O1)
endif()

if(MATUTE_BUILD_GUI)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Gui Widgets OpenGL OpenGLWidgets Svg DBus)
endif()

if(MATUTE_BUILD_TESTS)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
endif()

include(cmake/fetch_archive.cmake)
add_subdirectory(third_party/ghostty)
add_subdirectory(third_party/qrcodegen)

# Warning, sanitizer and hardening flags for our own targets only. Third-party
# headers (Qt, libghostty-vt) come in as SYSTEM includes so they never warn.
# NO_SANITIZE: build tools that run during the build (no ASan/UBSan there).
function(matute_target_defaults target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "NO_SANITIZE" "" "")

    target_compile_options(${target} PRIVATE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
        -Wnon-virtual-dtor -Wold-style-cast -Wnull-dereference
        -Wimplicit-fallthrough
    )

    if(MATUTE_WERROR)
        target_compile_options(${target} PRIVATE -Werror)
    endif()

    target_compile_definitions(${target} PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
        QT_NO_KEYWORDS
    )

    if(MATUTE_SANITIZE AND NOT ARG_NO_SANITIZE)
        target_compile_options(${target} PRIVATE
            -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined
        )

        target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    endif()
endfunction()

# App version, written at configure time so it only changes on a version bump.
# Most sources need just this; the commit lives in build_info.h, which changes
# with every commit and dirty/clean flip.
configure_file(cmake/version.h.in ${CMAKE_BINARY_DIR}/generated/version.h @ONLY)

# Build commit, regenerated on every build (only rewritten when it changes).
add_custom_target(matute_build_info
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
        -DOUTPUT=${CMAKE_BINARY_DIR}/generated/build_info.h
        -DFORCED_COMMIT=${MATUTE_BUILD_COMMIT}
        -P ${CMAKE_SOURCE_DIR}/cmake/build_info.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/generated/build_info.h
    COMMENT "Updating build info"
)

include(GNUInstallDirs)

add_subdirectory(src/common)
add_subdirectory(src/protocol)
add_subdirectory(src/config)
add_subdirectory(src/daemon)
add_subdirectory(src/ctl)

if(MATUTE_BUILD_WEB)
    add_subdirectory(src/web)
endif()

if(MATUTE_BUILD_GUI AND EXISTS ${CMAKE_SOURCE_DIR}/src/client/CMakeLists.txt)
    add_subdirectory(src/client)
endif()

if(MATUTE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(MATUTE_BUILD_FUZZERS)
    add_subdirectory(tests/fuzz)
endif()

configure_file(dist/matuted.service.in ${CMAKE_BINARY_DIR}/matuted.service @ONLY)
# Always lib/, never CMAKE_INSTALL_LIBDIR: on Debian-style multiarch that is
# lib/<triplet>, where systemd never looks for user units.
install(FILES ${CMAKE_BINARY_DIR}/matuted.service DESTINATION lib/systemd/user)
