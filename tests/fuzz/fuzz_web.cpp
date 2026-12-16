// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Arbitrary bytes as what a connection to matute-web sends first: the head
// finder, the request parser and everything that reads a parsed head. A head
// that parses must be within the limits the parser promises.

#include "web/assets.h"
#include "web/http_request.h"

#include <QByteArrayView>

#include <cstddef>
#include <cstdint>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace matute::web;
    const QByteArrayView input(data, static_cast<qsizetype>(size));
    const qsizetype length = headLength(input);

    if (length > input.size()) {
        std::abort();
    }

    // As the server does (the head it found), and on the raw input too.
    for (const QByteArrayView candidate : {length < 0 ? input : input.first(length), input}) {
        const auto head = parseRequestHead(candidate);

        if (!head) {
            continue;
        }

        if (candidate.size() > kMaxHeadBytes || head->headers.size() > static_cast<std::size_t>(kMaxHeaders) || !head->path.startsWith('/')) {
            std::abort();
        }

        static_cast<void>(isWebSocketUpgrade(*head));
        static_cast<void>(sameOrigin(*head));
        static_cast<void>(findAsset(head->path));
    }

    return 0;
}
