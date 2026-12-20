// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "common/unique_fd.h"

#include <QString>
#include <QStringList>

#include <cstdint>
#include <expected>
#include <optional>
#include <sys/types.h>

namespace matute::daemon {

struct PtySize {
    std::uint16_t cols = 80;
    std::uint16_t rows = 24;
    std::uint16_t cellWidth = 0;
    std::uint16_t cellHeight = 0;
};

struct SpawnSpec {
    // Absolute path of the program to execute.
    QString program;

    // Full argv, including argv[0].
    QStringList arguments;

    // Complete environment as KEY=VALUE entries.
    QStringList environment;

    // Working directory; falls back to fallbackDirectory (if set), then
    // $HOME, then "/". The fallbacks are tried in the child, so the daemon
    // never stats a directory (one on a dead network mount would hang it).
    QString workingDirectory;
    QString fallbackDirectory;

    PtySize size;
};

// A child process running on a pseudo-terminal. Owns the master side.
class PtyProcess {
public:
    // forkpty() + execve(). Everything the child needs is prepared before the
    // fork so the child only makes async-signal-safe calls.
    static std::expected<PtyProcess, SysError> spawn(const SpawnSpec& spec);

    PtyProcess(PtyProcess&&) noexcept = default;
    PtyProcess& operator=(PtyProcess&&) noexcept = default;
    PtyProcess(const PtyProcess&) = delete;
    PtyProcess& operator=(const PtyProcess&) = delete;
    ~PtyProcess() = default;

    [[nodiscard]] int masterFd() const { return m_master.get(); }
    [[nodiscard]] pid_t pid() const { return m_pid; }

    // TIOCSWINSZ; the kernel sends SIGWINCH to the foreground process group.
    std::expected<void, SysError> resize(PtySize size) const;

    // tcgetpgrp() on the master: the process group currently in the foreground.
    [[nodiscard]] std::optional<pid_t> foregroundProcessGroup() const;

    // Sends a signal to the child's process group (the shell is a session
    // leader), or to the child alone while that group doesn't exist yet.
    void signalGroup(int signalNumber) const;

private:
    PtyProcess(UniqueFd master, pid_t pid);

    UniqueFd m_master;
    pid_t m_pid = -1;
};

// The user's login shell: $MATUTE_SHELL (tests), the passwd entry, $SHELL, /bin/sh.
QString loginShell();

// The shell for a new pane: $MATUTE_SHELL (tests) first, then the configured
// one (a bare name is looked up in $PATH) if it's executable, else loginShell().
QString resolveShell(const QString& configured);

// Contents of /proc/<pid>/comm, or empty.
QString processName(pid_t pid);

// Target of /proc/<pid>/cwd, or empty.
QString processWorkingDirectory(pid_t pid);

} // namespace matute::daemon
