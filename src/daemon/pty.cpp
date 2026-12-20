// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/pty.h"

#include "common/logging.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <fcntl.h>
#include <limits>
#include <pty.h>
#include <pwd.h>
#include <string>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace matute::daemon {

namespace {

// Owns NUL-terminated strings and exposes them as a char* array for execve.
class CStringArray {
public:
    explicit CStringArray(const QStringList& items)
    {
        m_storage.reserve(static_cast<std::size_t>(items.size()));

        for (const QString& item : items) {
            m_storage.push_back(item.toStdString());
        }

        m_pointers.reserve(m_storage.size() + 1);

        for (std::string& item : m_storage) {
            m_pointers.push_back(item.data());
        }

        m_pointers.push_back(nullptr);
    }

    [[nodiscard]] char* const* data() const { return m_pointers.data(); }

private:
    std::vector<std::string> m_storage;
    std::vector<char*> m_pointers;
};

// Signals whose disposition the daemon changes; the child resets them.
constexpr std::array kResetSignals = {SIGCHLD, SIGTERM, SIGINT, SIGHUP, SIGPIPE, SIGQUIT};

// Runs in the forked child. Only async-signal-safe calls: chdir, sigaction,
// sigprocmask, execve, write, _exit.
[[noreturn]] void execChild(const char* program, char* const* argv, char* const* envp, const char* cwd, const char* fallbackCwd, const char* homeCwd)
{
    struct sigaction action {};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);

    for (const int signalNumber : kResetSignals) {
        ::sigaction(signalNumber, &action, nullptr);
    }

    sigset_t empty;
    sigemptyset(&empty);
    ::sigprocmask(SIG_SETMASK, &empty, nullptr);

    if (::chdir(cwd) != 0 && ::chdir(fallbackCwd) != 0 && ::chdir(homeCwd) != 0) {
        [[maybe_unused]] const int ignored = ::chdir("/");
    }

    ::execve(program, argv, envp);

    constexpr std::string_view message = "matute: failed to start the shell\r\n";
    [[maybe_unused]] const ssize_t written = ::write(STDERR_FILENO, message.data(), message.size());
    ::_exit(127);
}

// Pixel extent of `cells` cells of `cellSize` pixels for struct winsize; 0
// (unknown) when it doesn't fit, rather than a wrapped, wrong size.
unsigned short pixelExtent(std::uint16_t cells, std::uint16_t cellSize)
{
    const std::uint32_t pixels = std::uint32_t{cells} * cellSize;
    return pixels <= std::numeric_limits<unsigned short>::max() ? static_cast<unsigned short>(pixels) : 0;
}

} // namespace

PtyProcess::PtyProcess(UniqueFd master, pid_t pid)
    : m_master(std::move(master))
    , m_pid(pid)
{
}

std::expected<PtyProcess, SysError> PtyProcess::spawn(const SpawnSpec& spec)
{
    // Prepare everything before fork().
    const CStringArray argv(spec.arguments);
    const CStringArray envp(spec.environment);
    const std::string program = spec.program.toStdString();
    const std::string cwd = spec.workingDirectory.toStdString();
    const std::string home = QDir::homePath().toStdString();
    const std::string fallback = spec.fallbackDirectory.isEmpty() ? home : spec.fallbackDirectory.toStdString();

    struct winsize size {};
    size.ws_col = spec.size.cols;
    size.ws_row = spec.size.rows;
    size.ws_xpixel = pixelExtent(spec.size.cols, spec.size.cellWidth);
    size.ws_ypixel = pixelExtent(spec.size.rows, spec.size.cellHeight);

    int masterFd = -1;
    const pid_t pid = ::forkpty(&masterFd, nullptr, nullptr, &size);

    if (pid < 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("forkpty")));
    }

    if (pid == 0) {
        execChild(program.c_str(), argv.data(), envp.data(), cwd.c_str(), fallback.c_str(), home.c_str());
    }

    UniqueFd master(masterFd);

    // No pane will own the child: kill it rather than rely on the hangup
    // (a shell may ignore SIGHUP). reapChildren() collects it.
    const auto abandon = [pid](SysError error) {
        ::kill(pid, SIGKILL);
        return std::unexpected(std::move(error));
    };

    if (::fcntl(master.get(), F_SETFD, FD_CLOEXEC) != 0) {
        return abandon(SysError::fromErrno(QStringLiteral("fcntl(FD_CLOEXEC)")));
    }

    if (auto result = setNonBlocking(master.get(), true); !result) {
        return abandon(result.error());
    }

    qCDebug(lcPty) << "spawned" << spec.program << "pid" << pid << "in" << spec.workingDirectory;
    return PtyProcess(std::move(master), pid);
}

std::expected<void, SysError> PtyProcess::resize(PtySize size) const
{
    struct winsize ws {};
    ws.ws_col = size.cols;
    ws.ws_row = size.rows;
    ws.ws_xpixel = pixelExtent(size.cols, size.cellWidth);
    ws.ws_ypixel = pixelExtent(size.rows, size.cellHeight);

    if (::ioctl(m_master.get(), TIOCSWINSZ, &ws) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("ioctl(TIOCSWINSZ)")));
    }

    return {};
}

std::optional<pid_t> PtyProcess::foregroundProcessGroup() const
{
    const pid_t group = ::tcgetpgrp(m_master.get());

    if (group <= 0) {
        return std::nullopt;
    }

    return group;
}

void PtyProcess::signalGroup(int signalNumber) const
{
    // Right after forkpty() the child may not have called setsid() yet, so
    // its group doesn't exist: signal the shell itself then.
    if (m_pid > 0 && ::kill(-m_pid, signalNumber) != 0 && errno == ESRCH) {
        ::kill(m_pid, signalNumber);
    }
}

QString loginShell()
{
    QString forced = qEnvironmentVariable("MATUTE_SHELL");

    if (!forced.isEmpty()) {
        return forced;
    }

    std::vector<char> buffer(16384);
    struct passwd entry {};
    struct passwd* result = nullptr;

    if (::getpwuid_r(::getuid(), &entry, buffer.data(), buffer.size(), &result) == 0 && result != nullptr
        && result->pw_shell != nullptr && result->pw_shell[0] != '\0') {
        QString shell = QString::fromLocal8Bit(result->pw_shell);

        if (QFileInfo(shell).isExecutable()) {
            return shell;
        }
    }

    QString fromEnv = qEnvironmentVariable("SHELL");

    if (!fromEnv.isEmpty() && QFileInfo(fromEnv).isExecutable()) {
        return fromEnv;
    }

    return QStringLiteral("/bin/sh");
}

QString resolveShell(const QString& configured)
{
    if (configured.isEmpty() || qEnvironmentVariableIsSet("MATUTE_SHELL")) {
        return loginShell();
    }

    QString path = configured.contains(QLatin1Char('/')) ? configured : QStandardPaths::findExecutable(configured);

    if (!path.isEmpty() && QFileInfo(path).isExecutable() && !QFileInfo(path).isDir()) {
        return path;
    }

    qCWarning(lcPty) << "shell" << configured << "is not an executable; using the login shell";
    return loginShell();
}

QString processName(pid_t pid)
{
    QFile file(QStringLiteral("/proc/%1/comm").arg(pid));

    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    return QString::fromUtf8(file.read(256)).trimmed();
}

QString processWorkingDirectory(pid_t pid)
{
    return QFileInfo(QStringLiteral("/proc/%1/cwd").arg(pid)).symLinkTarget();
}

} // namespace matute::daemon
