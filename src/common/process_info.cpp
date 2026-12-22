// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/process_info.h"

#include <QFile>
#include <QFileInfo>

namespace matute {

QString processName(pid_t pid)
{
    QFile file(QStringLiteral("/proc/%1/comm").arg(pid));

    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    // The kernel keeps at most 16 bytes of it.
    return QString::fromUtf8(file.read(256)).trimmed();
}

QString processWorkingDirectory(pid_t pid)
{
    return QFileInfo(QStringLiteral("/proc/%1/cwd").arg(pid)).symLinkTarget();
}

} // namespace matute
