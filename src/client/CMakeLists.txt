# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# Everything except main(), so tests can link the GUI code.
add_library(matute_client STATIC
    box_drawing.cpp
    box_drawing.h
    daemon_client.cpp
    daemon_client.h
    key_bindings.cpp
    key_bindings.h
    key_map.cpp
    key_map.h
    main_window.cpp
    main_window.h
    screen_model.cpp
    screen_model.h
    screenshots.cpp
    screenshots.h
    terminal_renderer.cpp
    terminal_renderer.h
    terminal_view.cpp
    terminal_view.h
    theme.cpp
    theme.h
)

target_link_libraries(matute_client PUBLIC matute_protocol Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network)
matute_target_defaults(matute_client)

add_executable(matute main.cpp)
target_link_libraries(matute PRIVATE matute_client)
matute_target_defaults(matute)
install(TARGETS matute RUNTIME DESTINATION bin)
