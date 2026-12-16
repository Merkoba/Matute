# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# Tests run under the same sanitizers as the binaries (Debug builds),
# without a D-Bus session bus so no test can post a real desktop
# notification, and with Claude Code's and Matute's config dirs in the build
# tree so no test can reach the real ~/.claude/settings.json or the user's
# config.toml.
set(MATUTE_LSAN_SUPPRESSIONS ${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp)

function(matute_add_test name)
    cmake_parse_arguments(ARG "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${name} ${ARG_SOURCES})
    target_link_libraries(${name} PRIVATE Qt6::Test ${ARG_LIBS})
    matute_target_defaults(${name})

    # Tests dereference lookups directly (json::find(...)->array()->at(0)):
    # a null there is a test failure either way, and GCC 16 at -O3 flags every
    # such chain as a potential null dereference. App code keeps the warning.
    target_compile_options(${name} PRIVATE -Wno-null-dereference)

    add_test(NAME ${name} COMMAND ${name})

    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/matute-tests-have-no-bus;CLAUDE_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/claude-config;MATUTE_CONFIG_DIR=${CMAKE_CURRENT_BINARY_DIR}/matute-config;LSAN_OPTIONS=suppressions=${MATUTE_LSAN_SUPPRESSIONS}:print_suppressions=0;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;ASAN_OPTIONS=detect_leaks=1:abort_on_error=1"
        TIMEOUT 120
    )
endfunction()

matute_add_test(test_frame SOURCES test_frame.cpp LIBS matute_protocol)
matute_add_test(test_rpc SOURCES test_rpc.cpp LIBS matute_protocol)
matute_add_test(test_layout SOURCES test_layout.cpp LIBS matute_protocol)
matute_add_test(test_screen SOURCES test_screen.cpp LIBS matute_protocol)
matute_add_test(test_agent_state SOURCES test_agent_state.cpp LIBS matute_daemon)
matute_add_test(test_hooks SOURCES test_hooks.cpp LIBS matute_ctl)
matute_add_test(test_config SOURCES test_config.cpp LIBS matute_ctl)
matute_add_test(test_json_document SOURCES test_json_document.cpp LIBS matute_ctl)
matute_add_test(test_qr SOURCES test_qr.cpp LIBS matute_ctl)
matute_add_test(test_vt_terminal SOURCES test_vt_terminal.cpp LIBS matute_daemon)
matute_add_test(test_session_store SOURCES test_session_store.cpp LIBS matute_daemon)

# Drives a real daemon through matutectl and a raw protocol client (test_client.h).
matute_add_test(test_integration SOURCES test_integration.cpp test_client.cpp test_client.h LIBS matute_common matute_protocol Qt6::Network)
add_dependencies(test_integration matuted matutectl)

target_compile_definitions(test_integration PRIVATE
    MATUTED_PATH="$<TARGET_FILE:matuted>"
    MATUTECTL_PATH="$<TARGET_FILE:matutectl>"
)

if(MATUTE_BUILD_WEB)
    # test_integration turns the web client on and off: the daemon starts
    # the matute-web built next to it.
    add_dependencies(test_integration matute-web)

    # matute-web: request parsing, the token, and a WebSocket through an
    # in-process server to a real matuted.
    matute_add_test(test_web SOURCES test_web.cpp test_client.cpp test_client.h LIBS matute_web)
    add_dependencies(test_web matuted)
    target_compile_definitions(test_web PRIVATE MATUTED_PATH="$<TARGET_FILE:matuted>")
endif()

# GUI: screen model + renderer (offscreen), and the daemon connection against
# a real (auto-started) matuted.
if(TARGET matute_client)
    matute_add_test(test_client_render SOURCES test_client_render.cpp LIBS matute_client)
    matute_add_test(test_key_map SOURCES test_key_map.cpp LIBS matute_client)
    matute_add_test(test_settings_window SOURCES test_settings_window.cpp LIBS matute_client)
    matute_add_test(test_daemon_client SOURCES test_daemon_client.cpp LIBS matute_client)
    add_dependencies(test_daemon_client matuted matutectl)

    target_compile_definitions(test_daemon_client PRIVATE
        MATUTED_PATH="$<TARGET_FILE:matuted>"
        MATUTECTL_PATH="$<TARGET_FILE:matutectl>"
    )
endif()

# Screen update benchmark: built with the tests but not run by ctest
# (./run.sh --bench runs it from the Release build).
add_executable(bench_screen bench_screen.cpp)
target_link_libraries(bench_screen PRIVATE Qt6::Test matute_daemon)
matute_target_defaults(bench_screen)
