# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# Command implementations, shared with the GUI (hook install) and the tests.
add_library(matute_ctl STATIC
    commands.cpp
    commands.h
    hook_setup.cpp
    hook_setup.h
    hooks.cpp
    hooks.h
    json_document.cpp
    json_document.h
    layout_template.cpp
    layout_template.h
    qr_code.cpp
    qr_code.h
    rpc_client.cpp
    rpc_client.h
    web_address.cpp
    web_address.h
)

target_link_libraries(matute_ctl PUBLIC matute_config matute_protocol Qt6::Core Qt6::Network PRIVATE qrcodegen::qrcodegen)
matute_target_defaults(matute_ctl)

add_executable(matutectl main.cpp)
target_link_libraries(matutectl PRIVATE matute_ctl)
matute_target_defaults(matutectl)
install(TARGETS matutectl RUNTIME DESTINATION bin)
