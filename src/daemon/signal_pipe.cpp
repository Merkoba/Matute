// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/signal_pipe.h"

#include "common/logging.h"

#include <QSocketNotifier>

#include <array>
#include <atomic>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>

namespace matute::daemon {

namespace {

// The write end, readable from the signal handler. A plain int is unavoidable
// here (handlers can only touch lock-free atomics); the descriptor itself is
// owned by SignalPipe::m_pipe and this copy is cleared before it closes.
std::atomic<int> gSignalWriteFd{-1}; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables): see above

constexpr std::array kHandledSignals = {SIGCHLD, SIGTERM, SIGINT, SIGHUP};

// Async-signal-safe: only write() and errno save/restore.
extern "C" void onSignal(int signalNumber)
{
    const int savedErrno = errno;
    const int fd = gSignalWriteFd.load(std::memory_order_relaxed);

    if (fd >= 0) {
        const auto byte = static_cast<unsigned char>(signalNumber);

        // A full pipe means a wakeup is already pending, so a failed write is fine.
        [[maybe_unused]] const ssize_t written = ::write(fd, &byte, 1);
    }

    errno = savedErrno;
}

} // namespace

std::expected<SignalPipe*, SysError> SignalPipe::install(QObject* parent)
{
    auto pipe = makePipe(O_CLOEXEC | O_NONBLOCK);

    if (!pipe) {
        return std::unexpected(pipe.error());
    }

    gSignalWriteFd.store(pipe->writeEnd.get());

    struct sigaction action {};
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART | SA_NOCLDSTOP;

    for (const int signalNumber : kHandledSignals) {
        if (::sigaction(signalNumber, &action, nullptr) != 0) {
            // The pipe closes on return; the handler must not write to its number.
            const SysError error = SysError::fromErrno(QStringLiteral("sigaction"));
            gSignalWriteFd.store(-1);
            return std::unexpected(error);
        }
    }

    // Socket writes to a vanished client must fail with EPIPE instead of killing us.
    struct sigaction ignore {};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);

    if (::sigaction(SIGPIPE, &ignore, nullptr) != 0) {
        const SysError error = SysError::fromErrno(QStringLiteral("sigaction(SIGPIPE)"));
        gSignalWriteFd.store(-1);
        return std::unexpected(error);
    }

    // Qt parent ownership: the instance is deleted with its parent.
    return new SignalPipe(std::move(*pipe), parent);
}

SignalPipe::SignalPipe(Pipe pipe, QObject* parent)
    : QObject(parent)
    , m_pipe(std::move(pipe))
    , m_notifier(new QSocketNotifier(m_pipe.readEnd.get(), QSocketNotifier::Read, this))
{
    connect(m_notifier, &QSocketNotifier::activated, this, &SignalPipe::drain);
}

SignalPipe::~SignalPipe()
{
    struct sigaction action {};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);

    for (const int signalNumber : kHandledSignals) {
        ::sigaction(signalNumber, &action, nullptr);
    }

    gSignalWriteFd.store(-1);

    // Before m_pipe closes the read end it watches (children are deleted last).
    delete m_notifier;
}

void SignalPipe::drain()
{
    std::array<unsigned char, 64> bytes{};
    bool child = false;
    int termination = 0;

    for (;;) {
        const ssize_t count = ::read(m_pipe.readEnd.get(), bytes.data(), bytes.size());

        if (count <= 0) {
            break;
        }

        for (ssize_t i = 0; i < count; ++i) {
            const int signalNumber = bytes.at(static_cast<std::size_t>(i));

            if (signalNumber == SIGCHLD) {
                child = true;
            } else {
                termination = signalNumber;
            }
        }
    }

    if (child) {
        Q_EMIT childStateChanged();
    }

    if (termination != 0) {
        qCInfo(lcDaemon) << "received signal" << termination;
        Q_EMIT terminationRequested(termination);
    }
}

} // namespace matute::daemon
