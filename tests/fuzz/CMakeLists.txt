# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# libFuzzer targets. Requires clang; built by `./run.sh --fuzz` in build/fuzz.

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "MATUTE_BUILD_FUZZERS requires clang (CXX=clang++)")
endif()

function(matute_add_fuzzer name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE ${ARGN})
    matute_target_defaults(${name})
    target_compile_options(${name} PRIVATE -fsanitize=fuzzer)
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endfunction()

# Frame decoder + JSON-RPC parser + param/layout validation.
matute_add_fuzzer(fuzz_protocol fuzz_protocol.cpp matute_protocol)

# Arbitrary PTY output through VtTerminal.
matute_add_fuzzer(fuzz_vt fuzz_vt.cpp matute_daemon)

# Ordered JSON reader/writer (settings.json) and the Claude hook payload parser.
matute_add_fuzzer(fuzz_json fuzz_json.cpp matute_ctl)

# Settings files: TOML parsing, schema checks and copying settings in.
matute_add_fuzzer(fuzz_config fuzz_config.cpp matute_config)

# What a network connection sends to matute-web: the HTTP request head.
if(MATUTE_BUILD_WEB)
    matute_add_fuzzer(fuzz_web fuzz_web.cpp matute_web)
endif()
