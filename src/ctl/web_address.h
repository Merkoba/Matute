// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QStringList>

#include <expected>
#include <optional>
#include <vector>

namespace matute::ctl {

// Where the web client can be opened from other devices (`matutectl web`).

// The address `tailscale serve` gives the web client, read from the output
// of `tailscale serve status --json`: the https address whose handler
// forwards to this computer's `port` ("https://machine.tailnet.ts.net", with
// the handler's path if it isn't "/"). nullopt if nothing forwards there, the
// only forwards are public (Tailscale Funnel), or the text isn't what
// Tailscale prints.
std::optional<QString> servedAddress(QByteArrayView serveStatusJson, int port);

// One forward in Tailscale's serve configuration that leads to the web
// client's port: `scheme://host[:port]path` on the tailnet.
struct ServeForward {
    QString host;
    int port = 443;
    QString path = QStringLiteral("/");

    // False for one made with `tailscale serve --http`.
    bool https = true;

    bool operator==(const ServeForward&) const = default;
};

// Every forward to this computer's `port` in the output of
// `tailscale serve status --json`, sorted by host:port, then path. Empty if
// there is none or the text isn't what Tailscale prints.
std::vector<ServeForward> serveForwards(QByteArrayView serveStatusJson, int port);

// True if the place `tailscale serve --bg PORT` writes to (the root path of
// https port 443) already leads somewhere other than `port`: the command
// would replace what the user set up there.
bool serveRootTaken(QByteArrayView serveStatusJson, int port);

// A "host:port" that Tailscale Funnel opens to the public internet and that
// the page is (or would be) served at: one that forwards to `port`, or, when
// the page isn't on the tailnet yet, https 443, where `tailscale serve --bg
// PORT` writes. nullopt if there is none.
// The page is for the tailnet only (docs/web.md): with Funnel on there, its
// token would be all that stands between the internet and a shell.
std::optional<QString> funnelSite(QByteArrayView serveStatusJson, int port);

// The message for a site that funnelSite found.
QString funnelMessage(const QString& site);

// The arguments of the tailscale commands Matute runs: reading the serve
// configuration, forwarding the tailnet's https address to `port`, and
// removing one forward again.
QStringList serveStatusArguments();
QStringList serveStartArguments(int port);
QStringList serveStopArguments(const ServeForward& forward);

// What a command line of those arguments looks like, for showing the user.
QString tailscaleCommandLine(const QStringList& arguments);

// The tailscale program: $MATUTE_TAILSCALE if it is set (tests; set but
// empty means there is none), else the one in $PATH. Empty if there is none.
QString tailscaleProgram();

// How a tailscale command went: its standard output on its own (the serve
// configuration, when that was asked for) and everything it printed, for
// telling the user why it failed.
struct TailscaleRun {
    bool ok = false;
    bool timedOut = false;
    QByteArray output;
    QByteArray said;
};

// What to tell the user when a tailscale command failed: what it printed,
// or that it didn't answer.
QString tailscaleFailure(const QByteArray& output, bool timedOut);
QString tailscaleFailure(const TailscaleRun& run);

// What startServing checks in the serve configuration before it changes
// anything, so that the page is never made public, isn't put there twice
// and replaces nothing: the address the page has already, nullopt when
// `tailscale serve --bg PORT` may go ahead, or a message for the user.
std::expected<std::optional<QString>, QString> checkBeforeServing(QByteArrayView serveStatusJson, int port);

// The messages for no tailscale command, and for a serve command that
// worked but left no forward to the page.
QString noTailscaleMessage();
QString notListedMessage();

// The message for a root path that is taken (serveRootTaken).
QString serveRootTakenMessage(int port);

// How long the commands that change the configuration may take. Tailscale
// answers at once, except when serving isn't enabled for the tailnet yet:
// then it prints where to enable it and waits.
inline constexpr int kServeChangeTimeoutMs = 10'000;

// Reading the configuration is local and immediate; this only bounds a
// stuck one.
inline constexpr int kServeStatusTimeoutMs = 2000;

// Asks Tailscale (if it is installed and answers within a second or two)
// for the address it serves the web client's port at.
std::optional<QString> tailnetAddress(int port);

// Puts the web client's port on the tailnet (`tailscale serve --bg PORT`)
// unless it is there already, and returns its address. Fails with a message
// for the user: no Tailscale, Funnel is on where the page is or would be
// (funnelSite), something else is served at the root path, or what
// Tailscale answered. Blocks for up to kServeChangeTimeoutMs.
std::expected<QString, QString> startServing(int port);

// Removes every forward to the web client's port from Tailscale's serve
// configuration, leaving the user's other forwards alone. Returns how many
// it removed (0 also when Tailscale isn't installed: nothing forwards
// then), or a message for the user.
std::expected<int, QString> stopServing(int port);

// A base address the user gave (--url) as the page's address: http or https
// with a host, without a query or fragment, without a trailing slash.
// nullopt if it isn't such an address.
std::optional<QString> pageAddress(const QString& given);

} // namespace matute::ctl
