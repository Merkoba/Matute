# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# Everything except main(), so tests and fuzzers can link the daemon code.
add_library(matute_daemon STATIC
    agent_state.cpp
    agent_state.h
    client_connection.cpp
    client_connection.h
    lifecycle.cpp
    lifecycle.h
    pane.cpp
    pane.h
    pty.cpp
    pty.h
    screen_flusher.cpp
    screen_flusher.h
    server.cpp
    server.h
    session.cpp
    session.h
    session_store.cpp
    session_store.h
    signal_pipe.cpp
    signal_pipe.h
    vt_terminal.cpp
    vt_terminal.h
    web_bridge.cpp
    web_bridge.h
)

# The daemon links QtCore and QtNetwork only; nothing from QtGui/QtWidgets.
target_link_libraries(matute_daemon PUBLIC matute_protocol Qt6::Core Qt6::Network PRIVATE ghostty::vt)
matute_target_defaults(matute_daemon)

add_executable(matuted main.cpp)
target_link_libraries(matuted PRIVATE matute_daemon)
matute_target_defaults(matuted)
install(TARGETS matuted RUNTIME DESTINATION bin)
