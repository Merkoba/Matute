// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "common/unique_fd.h"

#include <QObject>

#include <expected>

class QSocketNotifier;

namespace matute::daemon {

// Self-pipe for POSIX signals. The handlers for SIGCHLD, SIGTERM, SIGINT and
// SIGHUP only write the signal number to a pipe; a QSocketNotifier on the read
// end turns that into Qt signals on the normal event loop. SIGPIPE is ignored.
// Only one instance may exist.
class SignalPipe : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SignalPipe)

public:
    static std::expected<SignalPipe*, SysError> install(QObject* parent);
    ~SignalPipe() override;

Q_SIGNALS:
    // At least one child changed state; reap with waitpid(WNOHANG) in a loop.
    void childStateChanged();

    // SIGTERM, SIGINT or SIGHUP was received.
    void terminationRequested(int signalNumber);

private:
    SignalPipe(Pipe pipe, QObject* parent);
    void drain();

    Pipe m_pipe;
    QSocketNotifier* m_notifier = nullptr;
};

} // namespace matute::daemon
