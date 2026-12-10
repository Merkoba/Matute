# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# User settings: the schema, config.toml parsing and checking, the generated
# reference. QtCore only; shared by the GUI and matutectl. The daemon doesn't
# read settings: the GUI sends what it needs (session.attach/configure).
add_library(matute_config STATIC
    config_file.cpp
    config_file.h
    layouts.cpp
    layouts.h
    schema.cpp
    schema.h
    settings.cpp
    settings.h
)

# toml++ is used header-only (config_file.cpp sets TOML_HEADER_ONLY and turns
# its exceptions off), so only its headers are needed, as SYSTEM includes.
find_path(MATUTE_TOMLPLUSPLUS_INCLUDE_DIR toml++/toml.hpp REQUIRED)
target_include_directories(matute_config SYSTEM PRIVATE ${MATUTE_TOMLPLUSPLUS_INCLUDE_DIR})

target_link_libraries(matute_config PUBLIC matute_common Qt6::Core)
matute_target_defaults(matute_config)
