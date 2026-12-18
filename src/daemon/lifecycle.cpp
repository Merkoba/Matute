// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/lifecycle.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <linux/close_range.h>

namespace matute::daemon {

namespace {

// How long the launching process waits for the daemon to come up.
constexpr int kReadyTimeoutMs = 5000;

constexpr char kReadyOk = 'k';
constexpr char kReadyFailed = 'f';

// In the launching process: waits for the readiness byte.
int waitForReady(const UniqueFd& readEnd)
{
    struct pollfd descriptor {};
    descriptor.fd = readEnd.get();
    descriptor.events = POLLIN;

    for (;;) {
        const int ready = ::poll(&descriptor, 1, kReadyTimeoutMs);

        if (ready < 0 && errno == EINTR) {
            continue;
        }

        if (ready <= 0) {
            return 1;
        }

        char byte = 0;
        const ssize_t count = ::read(readEnd.get(), &byte, 1);
        return count == 1 && byte == kReadyOk ? 0 : 1;
    }
}

// Points fd at path opened with flags; used for stdio redirection.
void redirect(int fd, const char* path, int flags)
{
    const int opened = ::open(path, flags | O_CLOEXEC, 0600);

    if (opened < 0) {
        return;
    }

    // fd was closed, so open() reused it: dup2 would be a no-op and the close
    // below would leave it free for a later socket to land on (and get our
    // stderr logging written into it). Keep it, minus O_CLOEXEC.
    if (opened == fd) {
        ::fcntl(fd, F_SETFD, 0);
        return;
    }

    ::dup2(opened, fd);
    ::close(opened);
}

} // namespace

std::expected<DetachResult, SysError> detach()
{
    auto pipe = makePipe(O_CLOEXEC);

    if (!pipe) {
        return std::unexpected(pipe.error());
    }

    const pid_t first = ::fork();

    if (first < 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("fork")));
    }

    if (first > 0) {
        // Original process: reap the intermediate child, then wait for readiness.
        pipe->writeEnd.reset();
        int status = 0;
        ::waitpid(first, &status, 0);
        return DetachResult{waitForReady(pipe->readEnd), UniqueFd()};
    }

    // Intermediate child: new session, then fork again so the daemon is not a
    // session leader and can never reacquire a controlling terminal.
    pipe->readEnd.reset();

    if (::setsid() < 0) {
        ::_exit(1);
    }

    const pid_t second = ::fork();

    if (second != 0) {
        ::_exit(second < 0 ? 1 : 0);
    }

    // Daemon process. Keep the readiness pipe on fd 3 and close everything else.
    if (::dup2(pipe->writeEnd.get(), 3) < 0) {
        ::_exit(1);
    }

    static_cast<void>(pipe->writeEnd.release());
    ::close_range(4, ~0U, 0);
    ::fcntl(3, F_SETFD, FD_CLOEXEC);
    redirect(STDIN_FILENO, "/dev/null", O_RDONLY);
    redirect(STDOUT_FILENO, "/dev/null", O_WRONLY);
    const QByteArray logFile = qgetenv("MATUTE_LOG_FILE");

    if (logFile.isEmpty()) {
        redirect(STDERR_FILENO, "/dev/null", O_WRONLY);
    } else {
        redirect(STDERR_FILENO, logFile.constData(), O_WRONLY | O_CREAT | O_APPEND);
    }

    // Don't keep the launching directory busy; panes default to $HOME.
    [[maybe_unused]] const int ignored = ::chdir("/");

    // The umask is left alone: shells inherit it, and files made in a pane
    // must follow the user's umask, as under the systemd unit. The daemon's
    // own files (socket, lock, session, history, token) set their modes.
    return DetachResult{std::nullopt, UniqueFd(3)};
}

void reportReady(UniqueFd& readyFd, bool ok)
{
    if (!readyFd.valid()) {
        return;
    }

    const char byte = ok ? kReadyOk : kReadyFailed;
    [[maybe_unused]] const ssize_t written = ::write(readyFd.get(), &byte, 1);
    readyFd.reset();
}

std::expected<std::optional<UniqueFd>, SysError> acquireInstanceLock(const QString& path)
{
    UniqueFd lock(::open(path.toLocal8Bit().constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600));

    if (!lock.valid()) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("open %1").arg(path)));
    }

    if (::flock(lock.get(), LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK) {
            return std::optional<UniqueFd>();
        }

        return std::unexpected(SysError::fromErrno(QStringLiteral("flock %1").arg(path)));
    }

    return std::optional<UniqueFd>(std::move(lock));
}

} // namespace matute::daemon
