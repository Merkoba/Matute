# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

add_library(matute_common STATIC
    logging.cpp
    logging.h
    peer_credentials.cpp
    peer_credentials.h
    process_info.cpp
    process_info.h
    runtime_paths.cpp
    runtime_paths.h
    sys_error.h
    unique_fd.cpp
    unique_fd.h
    web_token.cpp
    web_token.h
)

target_include_directories(matute_common PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated
)

target_link_libraries(matute_common PUBLIC Qt6::Core)
add_dependencies(matute_common matute_build_info)
matute_target_defaults(matute_common)
