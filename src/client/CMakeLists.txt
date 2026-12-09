# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# Everything except main(), so tests can link the GUI code.
add_library(matute_client STATIC
    daemon_client.cpp
    daemon_client.h
    main_window.cpp
    main_window.h
    theme.cpp
    theme.h
)

target_link_libraries(matute_client PUBLIC matute_protocol Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network)
matute_target_defaults(matute_client)

add_executable(matute main.cpp)
target_link_libraries(matute PRIVATE matute_client)
matute_target_defaults(matute)
install(TARGETS matute RUNTIME DESTINATION bin)
