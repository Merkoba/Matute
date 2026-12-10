// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "common/sys_error.h"

#include <expected>

#include <sys/types.h>

namespace matute {

// Who is on the other end of a connected Unix socket (SO_PEERCRED): the
// process that connected, or for a client, the process that called listen().
struct PeerCredentials {
    pid_t pid = 0;
    uid_t uid = 0;
};

// Reads the peer credentials of a connected Unix socket descriptor.
std::expected<PeerCredentials, SysError> peerCredentials(int descriptor);

} // namespace matute
