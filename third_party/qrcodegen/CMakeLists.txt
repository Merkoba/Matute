# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba
#
# Builds Project Nayuki's QR Code generator (C++, MIT; two files) from the
# pinned source and exposes it as the target qrcodegen::qrcodegen. Only
# src/ctl/qr_code.cpp uses it (`matutectl web --qr`).
#
#   MATUTE_QRCODEGEN_SRC  unpacked source directory (the flake and the
#                         PKGBUILD pass it). Unset: the pinned tarball is
#                         downloaded into the build tree (SHA256 checked).
#
# Pinned version: 1.8.0. Keep in sync with flake.nix and dist/arch/PKGBUILD.

set(QRCODEGEN_VERSION "1.8.0")
set(QRCODEGEN_SHA256 "2ec0a4d33d6f521c942eeaf473d42d5fe139abcfa57d2beffe10c5cf7d34ae60")

set(MATUTE_QRCODEGEN_SRC "$ENV{MATUTE_QRCODEGEN_SRC}" CACHE PATH "QR-Code-generator source directory (empty: download)")
set(qrcodegen_src "${MATUTE_QRCODEGEN_SRC}")

if(NOT qrcodegen_src)
    matute_fetch_archive(qrcodegen
        "https://github.com/nayuki/QR-Code-generator/archive/refs/tags/v${QRCODEGEN_VERSION}.tar.gz"
        ${QRCODEGEN_SHA256}
        "QR-Code-generator-${QRCODEGEN_VERSION}"
        qrcodegen_src
    )
endif()

if(NOT EXISTS "${qrcodegen_src}/cpp/qrcodegen.cpp")
    message(FATAL_ERROR "MATUTE_QRCODEGEN_SRC=${qrcodegen_src} does not hold the QR-Code-generator source (cpp/qrcodegen.cpp)")
endif()

# Third-party code: built without our warning flags, and its header comes in
# as a SYSTEM include so it never warns in our own files either.
add_library(matute_qrcodegen STATIC "${qrcodegen_src}/cpp/qrcodegen.cpp")
target_include_directories(matute_qrcodegen SYSTEM PUBLIC "${qrcodegen_src}/cpp")
set_target_properties(matute_qrcodegen PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(qrcodegen::qrcodegen ALIAS matute_qrcodegen)
