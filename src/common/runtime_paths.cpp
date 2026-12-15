// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/runtime_paths.h"

#include "common/sys_error.h"

#include <QDir>

#include <sys/stat.h>
#include <unistd.h>

namespace matute {

QString runtimeDir()
{
    QString overridden = qEnvironmentVariable("MATUTE_RUNTIME_DIR");

    if (!overridden.isEmpty()) {
        return overridden;
    }

    QString base = qEnvironmentVariable("XDG_RUNTIME_DIR");

    if (base.isEmpty()) {
        base = QStringLiteral("/run/user/%1").arg(::getuid());
    }

    return base + QStringLiteral("/matute");
}

QString clientSocketPath()
{
    if (qEnvironmentVariableIsEmpty("MATUTE_RUNTIME_DIR")) {
        QString fromPane = qEnvironmentVariable("MATUTE_SOCKET");

        if (!fromPane.isEmpty()) {
            return fromPane;
        }
    }

    return daemonSocketPath();
}

QString daemonSocketPath()
{
    return runtimeDir() + QStringLiteral("/matuted.sock");
}

QString lockFilePath()
{
    return runtimeDir() + QStringLiteral("/matuted.lock");
}

QString sessionFilePath()
{
    const QString name = QStringLiteral("/session.json");
    const QString overridden = qEnvironmentVariable("MATUTE_STATE_DIR");

    if (!overridden.isEmpty()) {
        return overridden + name;
    }

    if (!qEnvironmentVariableIsEmpty("MATUTE_RUNTIME_DIR")) {
        return runtimeDir() + name;
    }

    QString base = qEnvironmentVariable("XDG_STATE_HOME");

    // The XDG spec ignores relative paths.
    if (!QDir::isAbsolutePath(base)) {
        base = QDir::homePath() + QStringLiteral("/.local/state");
    }

    return base + QStringLiteral("/matute") + name;
}

std::expected<void, QString> ensureRuntimeDir()
{
    const QByteArray path = runtimeDir().toLocal8Bit();

    if (::mkdir(path.constData(), 0700) != 0 && errno != EEXIST) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("mkdir %1").arg(runtimeDir())).message());
    }

    struct stat info {};

    if (::lstat(path.constData(), &info) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("stat %1").arg(runtimeDir())).message());
    }

    if (!S_ISDIR(info.st_mode)) {
        return std::unexpected(QStringLiteral("%1 is not a directory").arg(runtimeDir()));
    }

    if (info.st_uid != ::getuid()) {
        return std::unexpected(QStringLiteral("%1 is owned by another user").arg(runtimeDir()));
    }

    if ((info.st_mode & 0077) != 0) {
        return std::unexpected(
            QStringLiteral("%1 is accessible by other users (mode %2); expected 0700")
                .arg(runtimeDir())
                .arg(info.st_mode & 0777, 0, 8)
        );
    }

    return {};
}

} // namespace matute
