// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/qr_code.h"

#include <qrcodegen.hpp>

#include <exception>

namespace matute::ctl {

namespace {

// Light modules a scanner wants on every side of the code.
constexpr int kQuietZone = 4;

// Black on white in the 256-color palette (16 and 231 are the cube's exact
// black and white, which themes don't restyle the way they do colors 0-15).
constexpr QLatin1StringView kColorsOn{"\x1b[38;5;16m\x1b[48;5;231m"};
constexpr QLatin1StringView kColorsOff{"\x1b[0m"};

} // namespace

bool QrMatrix::dark(int x, int y) const
{
    if (x < 0 || y < 0 || x >= size || y >= size) {
        return false;
    }

    return modules[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)];
}

std::expected<QrMatrix, QString> encodeQr(const QString& text)
{
    // The library reports a text that doesn't fit by throwing; this is the
    // one place that turns it into a value.
    try {
        const qrcodegen::QrCode code = qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
        QrMatrix matrix;
        matrix.size = code.getSize();
        matrix.modules.reserve(static_cast<std::size_t>(matrix.size) * static_cast<std::size_t>(matrix.size));

        for (int y = 0; y < matrix.size; ++y) {
            for (int x = 0; x < matrix.size; ++x) {
                matrix.modules.push_back(code.getModule(x, y));
            }
        }

        return matrix;
    } catch (const std::exception& error) {
        return std::unexpected(QStringLiteral("cannot make a QR code: %1").arg(QString::fromUtf8(error.what())));
    }
}

QString renderQr(const QrMatrix& matrix)
{
    QString out;
    const int first = -kQuietZone;
    const int last = matrix.size + kQuietZone;

    // Each line of text shows two rows of modules: the upper half of the
    // character cell is one, the lower half the next.
    for (int y = first; y < last; y += 2) {
        out.append(kColorsOn);

        for (int x = first; x < last; ++x) {
            const bool top = matrix.dark(x, y);
            const bool bottom = matrix.dark(x, y + 1);

            if (top && bottom) {
                out.append(QChar(0x2588));
            } else if (top) {
                out.append(QChar(0x2580));
            } else if (bottom) {
                out.append(QChar(0x2584));
            } else {
                out.append(QLatin1Char(' '));
            }
        }

        out.append(kColorsOff);
        out.append(QLatin1Char('\n'));
    }

    return out;
}

} // namespace matute::ctl
