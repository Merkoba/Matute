# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

add_library(matute_protocol STATIC
    frame.cpp
    frame.h
    layout.cpp
    layout.h
    messages.cpp
    messages.h
    params.cpp
    params.h
    rpc.cpp
    rpc.h
    screen.cpp
    screen.h
)

target_link_libraries(matute_protocol PUBLIC matute_common Qt6::Core)
matute_target_defaults(matute_protocol)
