// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>

#include <expected>
#include <vector>

namespace matute::ctl {

// QR codes for `matutectl web --qr`: a link a phone's camera can read off
// the terminal. qr_code.cpp is the only user of the QR library.

// A QR code's modules: a square, true where a module is dark.
struct QrMatrix {
    int size = 0;

    // Row by row, size * size entries.
    std::vector<bool> modules;

    // The module at column x, row y; light for anything outside the square.
    [[nodiscard]] bool dark(int x, int y) const;
};

// The QR code of text (error correction level M), or why there is none
// (a text too long for a QR code).
std::expected<QrMatrix, QString> encodeQr(const QString& text);

// The code as lines for a terminal, two rows of modules per line of text
// (half-block characters), with the quiet zone scanners need around it.
// Drawn black on white with ANSI colors whatever the terminal's own are: a
// code in light-on-dark is one many scanners don't read.
QString renderQr(const QrMatrix& matrix);

} // namespace matute::ctl
