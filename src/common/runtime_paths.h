// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>

#include <expected>

namespace matute {

// Directory holding the socket and lock file:
// $MATUTE_RUNTIME_DIR, else $XDG_RUNTIME_DIR/matute, else /run/user/<uid>/matute.
QString runtimeDir();

// Socket a client should connect to. An explicit MATUTE_RUNTIME_DIR wins, then
// MATUTE_SOCKET (set inside panes), then the default runtime directory.
QString clientSocketPath();

// Socket the daemon listens on: runtimeDir()/matuted.sock.
QString daemonSocketPath();

// Single-instance lock file: runtimeDir()/matuted.lock.
QString lockFilePath();

// Creates runtimeDir() with mode 0700 if needed and verifies that it is owned
// by us and not accessible to anyone else.
std::expected<void, QString> ensureRuntimeDir();

} // namespace matute
