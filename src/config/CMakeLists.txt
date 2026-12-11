# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# User settings: the schema, config.toml parsing and checking, the generated
# reference. QtCore only; shared by the GUI and matutectl. The daemon doesn't
# read settings: the GUI sends what it needs (session.attach/configure).
add_library(matute_config STATIC
    config_file.cpp
    config_file.h
    keybindings.cpp
    keybindings.h
    layouts.cpp
    layouts.h
    schema.cpp
    schema.h
    settings.cpp
    settings.h
)

# toml++ is used header-only (config_file.cpp sets TOML_HEADER_ONLY and turns
# its exceptions off), so only its headers are needed, as SYSTEM includes.
#
# NO_CACHE: a cached path would keep pointing at an older toml++ store path
# after the flake changes it. 3.5.1 is the minimum because 3.4.0 reaches a
# __builtin_assume (UB in Release) on table headers like `[!` or `[` + newline.
find_path(matute_toml_include_dir toml++/toml.hpp REQUIRED NO_CACHE)
file(STRINGS "${matute_toml_include_dir}/toml++/impl/version.hpp" matute_toml_version_lines REGEX "^#define TOML_LIB_(MAJOR|MINOR|PATCH) ")
string(REGEX REPLACE ".*TOML_LIB_MAJOR ([0-9]+).*TOML_LIB_MINOR ([0-9]+).*TOML_LIB_PATCH ([0-9]+).*" "\\1.\\2.\\3" matute_toml_version "${matute_toml_version_lines}")

if(matute_toml_version VERSION_LESS 3.5.1)
    message(FATAL_ERROR "toml++ ${matute_toml_version} at ${matute_toml_include_dir} is too old; Matute needs 3.5.1 or newer (use the flake's devShell)")
endif()

target_include_directories(matute_config SYSTEM PRIVATE ${matute_toml_include_dir})

target_link_libraries(matute_config PUBLIC matute_common Qt6::Core)
matute_target_defaults(matute_config)
