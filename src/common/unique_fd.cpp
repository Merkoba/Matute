// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/unique_fd.h"

#include <array>
#include <fcntl.h>
#include <unistd.h>

namespace matute {

UniqueFd::~UniqueFd()
{
    reset();
}

UniqueFd& UniqueFd::operator=(UniqueFd&& other) noexcept
{
    if (this != &other) {
        reset(other.release());
    }

    return *this;
}

void UniqueFd::reset(int fd) noexcept
{
    if (m_fd >= 0 && m_fd != fd) {
        // close() is not retried on EINTR on Linux: the descriptor is freed either way.
        ::close(m_fd);
    }

    m_fd = fd;
}

std::expected<Pipe, SysError> makePipe(int flags)
{
    std::array<int, 2> fds = {-1, -1};

    if (::pipe2(fds.data(), flags) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("pipe2")));
    }

    return Pipe{UniqueFd(fds[0]), UniqueFd(fds[1])};
}

std::expected<void, SysError> setNonBlocking(int fd, bool enabled)
{
    const int flags = ::fcntl(fd, F_GETFL);

    if (flags < 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("fcntl(F_GETFL)")));
    }

    const int wanted = enabled ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);

    if (wanted != flags && ::fcntl(fd, F_SETFL, wanted) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("fcntl(F_SETFL)")));
    }

    return {};
}

} // namespace matute
