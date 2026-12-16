// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArray>
#include <QByteArrayView>

#include <expected>
#include <utility>
#include <vector>

namespace matute::web {

// The head of an HTTP/1.1 request (request line + headers), as much as
// matute-web needs of one: it serves a handful of files and upgrades one
// path to a WebSocket (docs/web.md). Bodies are never read.

// Longest head accepted; a browser's is a few hundred bytes.
inline constexpr qsizetype kMaxHeadBytes = qsizetype{16} * 1024;

inline constexpr int kMaxHeaders = 64;

struct RequestHead {
    QByteArray method;

    // The request target up to its "?" (the query is dropped).
    QByteArray path;

    // Names lowercased, values trimmed, in the order received.
    std::vector<std::pair<QByteArray, QByteArray>> headers;

    // The first header of that (lowercase) name, or an empty view.
    [[nodiscard]] QByteArrayView header(QByteArrayView name) const;
};

// The length of the head in data, its closing blank line included, or -1
// if the blank line hasn't arrived yet.
qsizetype headLength(QByteArrayView data);

// Parses a complete head (data up to and including the blank line).
// std::unexpected for anything that isn't a well-formed HTTP/1.x request.
std::expected<RequestHead, QByteArray> parseRequestHead(QByteArrayView data);

// True for a request that asks to switch to the WebSocket protocol.
bool isWebSocketUpgrade(const RequestHead& head);

// True if the page that makes the request was served by this server: its
// Origin names the same host (and port) as the request's Host (or its
// X-Forwarded-Host, behind a proxy). A request
// without an Origin doesn't come from a page at all, and is not allowed
// either, so that another site open in the user's browser can't talk to
// the socket.
bool sameOrigin(const RequestHead& head);

} // namespace matute::web
