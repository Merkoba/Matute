# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba
#
# Download fallback for builds outside Nix. The flake (and distro packages)
# pass every third-party source in as a path, so nothing here runs there; a
# plain `cmake -B build` on another distro uses it to fetch the pinned sources.

# Downloads `url` into the build tree, checks it against `sha256` and unpacks
# it once; later configures reuse the unpacked copy. `top_dir` is the single
# directory the archive unpacks to. Sets `out_var` to that directory's path.
function(matute_fetch_archive name url sha256 top_dir out_var)
    set(dest "${CMAKE_BINARY_DIR}/_deps/${name}")
    set(stamp "${dest}/.matute-sha256")
    set(result "${dest}/${top_dir}")

    if(EXISTS "${stamp}" AND IS_DIRECTORY "${result}")
        file(READ "${stamp}" unpacked_sha256)

        if(unpacked_sha256 STREQUAL sha256)
            set(${out_var} "${result}" PARENT_SCOPE)
            return()
        endif()
    endif()

    set(archive "${CMAKE_BINARY_DIR}/_deps/${name}.download")
    message(STATUS "Downloading ${name}: ${url}")

    file(DOWNLOAD "${url}" "${archive}"
        EXPECTED_HASH SHA256=${sha256}
        TLS_VERIFY ON
        STATUS download_status
    )

    list(GET download_status 0 download_code)

    if(NOT download_code EQUAL 0)
        list(GET download_status 1 download_error)
        file(REMOVE "${archive}")
        message(FATAL_ERROR "Could not download ${name} from ${url}: ${download_error}")
    endif()

    file(REMOVE_RECURSE "${dest}")
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${dest}")
    file(REMOVE "${archive}")

    if(NOT IS_DIRECTORY "${result}")
        message(FATAL_ERROR "${name}: expected ${top_dir}/ inside ${url}")
    endif()

    file(WRITE "${stamp}" "${sha256}")
    set(${out_var} "${result}" PARENT_SCOPE)
endfunction()
