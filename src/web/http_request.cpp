// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "web/http_request.h"

#include <algorithm>

namespace matute::web {

namespace {

// The characters a token may have besides letters and digits.
constexpr QByteArrayView kTokenPunctuation{"!#$%&'*+-.^_`|~"};

// A token as HTTP defines it for methods and header names (RFC 9110 §5.6.2).
bool isToken(QByteArrayView text)
{
    return !text.isEmpty() && std::ranges::all_of(text, [](char c) {
        const bool alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        return alnum || kTokenPunctuation.contains(c);
    });
}

// Printable ASCII only: no controls, no bytes above 0x7E.
bool isPrintable(QByteArrayView text)
{
    return std::ranges::all_of(text, [](char c) {
        return c >= 0x20 && c <= 0x7E;
    });
}

// True if a comma-separated header value lists the word (any letter case).
bool listsWord(QByteArrayView value, QByteArrayView word)
{
    while (!value.isEmpty()) {
        const qsizetype comma = value.indexOf(',');
        const QByteArrayView item = (comma < 0 ? value : value.first(comma)).trimmed();

        if (item.compare(word, Qt::CaseInsensitive) == 0) {
            return true;
        }

        if (comma < 0) {
            break;
        }

        value = value.sliced(comma + 1);
    }

    return false;
}

} // namespace

QByteArrayView RequestHead::header(QByteArrayView name) const
{
    for (const auto& [key, value] : headers) {
        if (key == name) {
            return value;
        }
    }

    return {};
}

qsizetype headLength(QByteArrayView data)
{
    const qsizetype end = data.indexOf("\r\n\r\n");
    return end < 0 ? -1 : end + 4;
}

std::expected<RequestHead, QByteArray> parseRequestHead(QByteArrayView data)
{
    if (data.size() > kMaxHeadBytes || !data.endsWith("\r\n\r\n")) {
        return std::unexpected(QByteArrayLiteral("incomplete or oversized head"));
    }

    // Without the blank line that ends the head.
    data.chop(4);

    RequestHead head;
    bool first = true;

    while (!data.isEmpty() || first) {
        const qsizetype end = data.indexOf("\r\n");
        const QByteArrayView line = end < 0 ? data : data.first(end);
        data = end < 0 ? QByteArrayView() : data.sliced(end + 2);

        if (!isPrintable(line)) {
            return std::unexpected(QByteArrayLiteral("control characters in the head"));
        }

        if (first) {
            // "GET /path HTTP/1.1"
            first = false;
            const qsizetype methodEnd = line.indexOf(' ');
            const qsizetype targetEnd = line.lastIndexOf(' ');

            if (methodEnd <= 0 || targetEnd <= methodEnd + 1) {
                return std::unexpected(QByteArrayLiteral("malformed request line"));
            }

            const QByteArrayView method = line.first(methodEnd);
            const QByteArrayView target = line.sliced(methodEnd + 1, targetEnd - methodEnd - 1);
            const QByteArrayView version = line.sliced(targetEnd + 1);

            if (!isToken(method) || !target.startsWith('/') || target.contains(' ') || (version != "HTTP/1.1" && version != "HTTP/1.0")) {
                return std::unexpected(QByteArrayLiteral("malformed request line"));
            }

            const qsizetype query = target.indexOf('?');
            head.method = method.toByteArray();
            head.path = (query < 0 ? target : target.first(query)).toByteArray();
            continue;
        }

        const qsizetype colon = line.indexOf(':');

        // No folded lines, no space before the colon (RFC 9112 §5.1).
        if (colon <= 0 || !isToken(line.first(colon))) {
            return std::unexpected(QByteArrayLiteral("malformed header"));
        }

        if (head.headers.size() >= static_cast<std::size_t>(kMaxHeaders)) {
            return std::unexpected(QByteArrayLiteral("too many headers"));
        }

        head.headers.emplace_back(line.first(colon).toByteArray().toLower(), line.sliced(colon + 1).trimmed().toByteArray());
    }

    return head;
}

bool isWebSocketUpgrade(const RequestHead& head)
{
    return head.method == "GET"
        && listsWord(head.header("upgrade"), "websocket")
        && listsWord(head.header("connection"), "upgrade");
}

bool sameOrigin(const RequestHead& head)
{
    const QByteArrayView host = head.header("host");
    const QByteArrayView forwarded = head.header("x-forwarded-host");
    QByteArrayView origin = head.header("origin");

    if (host.isEmpty() || origin.isEmpty()) {
        return false;
    }

    // "https://host[:port]": whatever the scheme (a proxy in front, such as
    // `tailscale serve`, speaks https to the browser and http to us), the
    // host and port are what the browser also put in Host.
    const qsizetype scheme = origin.indexOf("://");

    if (scheme <= 0) {
        return false;
    }

    origin = origin.sliced(scheme + 3);

    // A proxy that puts its target in Host says what the browser asked for
    // in X-Forwarded-Host. A page can't set either on a WebSocket request.
    return origin.compare(host, Qt::CaseInsensitive) == 0
        || (!forwarded.isEmpty() && origin.compare(forwarded, Qt::CaseInsensitive) == 0);
}

} // namespace matute::web
