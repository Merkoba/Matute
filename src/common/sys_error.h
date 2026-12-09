// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>

#include <cerrno>
#include <cstring>

namespace matute {

// A failed system call: what we tried and the errno it produced.
struct SysError {
    QString what;
    int code = 0;

    // Captures the current errno.
    static SysError fromErrno(QString what)
    {
        return SysError{std::move(what), errno};
    }

    [[nodiscard]] QString message() const
    {
        if (code == 0) {
            return what;
        }

        return QStringLiteral("%1: %2").arg(what, QString::fromLocal8Bit(std::strerror(code)));
    }
};

} // namespace matute
