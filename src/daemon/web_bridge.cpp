// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/web_bridge.h"

#include "common/logging.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <array>
#include <csignal>
#include <cstring>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

// The process environment. POSIX leaves declaring it to the program; glibc's
// unistd.h also does under _GNU_SOURCE, which makes this one look redundant.
// It is the C library's variable, so its type and constness aren't ours to pick.
extern char** environ; // NOLINT(readability-redundant-declaration,cppcoreguidelines-avoid-non-const-global-variables)

namespace matute::daemon {

WebBridge::WebBridge(QObject* parent)
    : QObject(parent)
    , m_retry(new QTimer(this))
{
    m_retry->setSingleShot(true);
    connect(m_retry, &QTimer::timeout, this, &WebBridge::start);
}

WebBridge::~WebBridge()
{
    stop();
}

QString WebBridge::findProgram()
{
    const QDir dir(QCoreApplication::applicationDirPath());

    for (const QString& candidate : {dir.filePath(QStringLiteral("matute-web")), dir.filePath(QStringLiteral("../web/matute-web"))}) {
        const QFileInfo info(candidate);

        if (info.isFile() && info.isExecutable()) {
            return QDir::cleanPath(info.absoluteFilePath());
        }
    }

    return QStandardPaths::findExecutable(QStringLiteral("matute-web"));
}

void WebBridge::configure(bool enabled, int port)
{
    if (enabled == m_enabled && port == m_port) {
        return;
    }

    m_enabled = enabled;
    m_port = port;
    m_restarts = 0;
    stop();

    if (enabled) {
        start();
    }
}

void WebBridge::start()
{
    if (!m_enabled || m_pid > 0) {
        return;
    }

    const std::string program = findProgram().toStdString();

    if (program.empty()) {
        qCWarning(lcDaemon) << "web.enabled is set but matute-web was not found next to matuted or in $PATH";
        return;
    }

    // --with-parent: the bridge ends with this daemon, even if it crashes.
    std::string name = "matute-web";
    std::string portOption = "--port";
    std::string portValue = std::to_string(m_port);
    std::string parentOption = "--with-parent";
    std::array<char*, 5> argv = {name.data(), portOption.data(), portValue.data(), parentOption.data(), nullptr};

    // The child starts with no signal blocked and the default action for
    // everything (the daemon's handlers would not survive the exec anyway,
    // but an ignored signal would). Every descriptor the daemon holds is
    // close-on-exec, so the bridge inherits only stdio.
    posix_spawnattr_t attributes;
    sigset_t none;
    sigset_t all;
    sigemptyset(&none);
    sigfillset(&all);
    posix_spawnattr_init(&attributes);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setsigdefault(&attributes, &all);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = -1;
    const int error = ::posix_spawn(&pid, program.c_str(), nullptr, &attributes, argv.data(), environ);
    posix_spawnattr_destroy(&attributes);

    if (error != 0) {
        qCWarning(lcDaemon) << "cannot start" << program.c_str() << ":" << std::strerror(error);
        return;
    }

    m_pid = pid;
    m_running.start();
    qCInfo(lcDaemon) << "started matute-web, pid" << pid << "port" << m_port;
}

void WebBridge::stop()
{
    m_retry->stop();

    if (m_pid <= 0) {
        return;
    }

    // Its exit is reaped like any child's; until then it is remembered so
    // that the pid isn't taken for a pane's.
    ::kill(m_pid, SIGTERM);
    m_stopping.push_back(m_pid);
    m_pid = -1;
}

bool WebBridge::handleChildExit(pid_t pid, int waitStatus)
{
    if (std::erase(m_stopping, pid) > 0) {
        return true;
    }

    if (pid != m_pid) {
        return false;
    }

    m_pid = -1;

    if (!m_enabled) {
        return true;
    }

    // It wasn't asked to exit: a crash, or a port that is taken.
    if (m_running.elapsed() >= kStableMs) {
        m_restarts = 0;
    }

    const int code = WIFEXITED(waitStatus) ? WEXITSTATUS(waitStatus) : -1;

    if (m_restarts >= kMaxRestarts) {
        qCWarning(lcDaemon) << "matute-web keeps exiting (status" << code << "); not starting it again until web settings change";
        return true;
    }

    const int delayMs = 1000 << m_restarts;
    ++m_restarts;
    qCWarning(lcDaemon) << "matute-web exited (status" << code << "); starting it again in" << delayMs << "ms";
    m_retry->start(delayMs);
    return true;
}

} // namespace matute::daemon
