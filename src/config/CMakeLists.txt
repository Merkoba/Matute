# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba

# User settings: the schema, config.toml parsing and checking, the generated
# reference. QtCore only; shared by the GUI and matutectl. The daemon doesn't
# read settings: the GUI sends what it needs (session.attach/configure).
add_library(matute_config STATIC
    buttons.cpp
    buttons.h
    color_themes.cpp
    color_themes.h
    combo.cpp
    combo.h
    config_file.cpp
    config_file.h
    custom_shortcuts.cpp
    custom_shortcuts.h
    keybindings.cpp
    keybindings.h
    layout_edit.cpp
    layout_edit.h
    layouts.cpp
    layouts.h
    schema.cpp
    schema.h
    settings.cpp
    settings.h
    tab_symbols.cpp
    tab_symbols.h
)

# toml++ is used header-only (config_file.cpp sets TOML_HEADER_ONLY and turns
# its exceptions off), so only its headers are needed, as SYSTEM includes.
#
# NO_CACHE: a cached path would keep pointing at an older toml++ store path
# after the flake changes it. 3.5.1 is the minimum because 3.4.0 reaches a
# __builtin_assume (UB in Release) on table headers like `[!` or `[` + newline.
# Most distros still ship 3.4.0, so without a new enough system copy the
# pinned 3.5.1 headers are downloaded into the build tree instead.
set(matute_toml_min_version 3.5.1)
find_path(matute_toml_include_dir toml++/toml.hpp NO_CACHE)

set(matute_toml_version_header "${matute_toml_include_dir}/toml++/impl/version.hpp")

# toml++ 2.x keeps its version elsewhere; no version.hpp means too old.
if(matute_toml_include_dir AND NOT EXISTS "${matute_toml_version_header}")
    message(STATUS "toml++ at ${matute_toml_include_dir} is older than ${matute_toml_min_version}; downloading ${matute_toml_min_version}")
    unset(matute_toml_include_dir)
endif()

if(matute_toml_include_dir)
    file(STRINGS "${matute_toml_version_header}" matute_toml_version_lines REGEX "^#define TOML_LIB_(MAJOR|MINOR|PATCH) ")
    string(REGEX REPLACE ".*TOML_LIB_MAJOR ([0-9]+).*TOML_LIB_MINOR ([0-9]+).*TOML_LIB_PATCH ([0-9]+).*" "\\1.\\2.\\3" matute_toml_version "${matute_toml_version_lines}")

    if(matute_toml_version VERSION_LESS matute_toml_min_version)
        message(STATUS "toml++ ${matute_toml_version} at ${matute_toml_include_dir} is older than ${matute_toml_min_version}; downloading ${matute_toml_min_version}")
        unset(matute_toml_include_dir)
    endif()
endif()

if(NOT matute_toml_include_dir)
    matute_fetch_archive(tomlplusplus
        "https://github.com/marzer/tomlplusplus/archive/refs/tags/v${matute_toml_min_version}.tar.gz"
        4821c769370a6489b6a37814f16f3769eee0f2e733a5c129d5d99e2515a95c2b
        "tomlplusplus-${matute_toml_min_version}"
        matute_toml_root
    )

    set(matute_toml_include_dir "${matute_toml_root}/include")
endif()

target_include_directories(matute_config SYSTEM PRIVATE ${matute_toml_include_dir})

# matute_protocol for the tab colors a layout can name (protocol::kTabColors).
target_link_libraries(matute_config PUBLIC matute_common matute_protocol Qt6::Core)
matute_target_defaults(matute_config)
