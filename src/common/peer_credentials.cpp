// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/peer_credentials.h"

#include <sys/socket.h>

namespace matute {

std::expected<PeerCredentials, SysError> peerCredentials(int descriptor)
{
    struct ucred credentials {};
    socklen_t length = sizeof(credentials);

    if (::getsockopt(descriptor, SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("getsockopt(SO_PEERCRED)")));
    }

    return PeerCredentials{.pid = credentials.pid, .uid = credentials.uid};
}

} // namespace matute
