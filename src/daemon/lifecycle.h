// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "common/unique_fd.h"

#include <QString>

#include <expected>
#include <optional>

namespace matute::daemon {

// Result of detach(): in the original process, the exit code to return
// (after the daemon reported readiness or failure). In the daemon process,
// the descriptor to report readiness on.
struct DetachResult {
    std::optional<int> parentExitCode;
    UniqueFd readyFd;
};

// Double-forks into a new session, closes inherited descriptors and points
// stdio at /dev/null (stderr at $MATUTE_LOG_FILE if set). Must run before any
// threads exist (i.e. before QCoreApplication). The original process waits up
// to a few seconds until the daemon calls reportReady().
std::expected<DetachResult, SysError> detach();

// Tells the waiting parent (if any) that the daemon is up (or already ran).
void reportReady(UniqueFd& readyFd, bool ok);

// Takes the single-instance lock (flock on the lock file). Returns the open
// lock file on success, std::nullopt if another daemon holds it.
std::expected<std::optional<UniqueFd>, SysError> acquireInstanceLock(const QString& path);

} // namespace matute::daemon
