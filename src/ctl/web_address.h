// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArrayView>
#include <QString>

#include <optional>

namespace matute::ctl {

// Where the web client can be opened from other devices (`matutectl web`).

// The address `tailscale serve` gives the web client, read from the output
// of `tailscale serve status --json`: the https address whose handler
// forwards to this computer's `port` ("https://machine.tailnet.ts.net", with
// the handler's path if it isn't "/"). nullopt if nothing forwards there or
// the text isn't what Tailscale prints.
std::optional<QString> servedAddress(QByteArrayView serveStatusJson, int port);

// Asks Tailscale (if it is installed and answers within a second or two)
// for the address it serves the web client's port at.
std::optional<QString> tailnetAddress(int port);

// A base address the user gave (--url) as the page's address: http or https
// with a host, without a query or fragment, without a trailing slash.
// nullopt if it isn't such an address.
std::optional<QString> pageAddress(const QString& given);

} // namespace matute::ctl
