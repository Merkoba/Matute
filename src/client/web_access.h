// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "ctl/qr_code.h"

#include <QString>
#include <QWidget>

#include <expected>
#include <functional>
#include <optional>

namespace matute::client {

class Overlay;

// What the Web Access card shows (docs/web.md): the same things
// `matutectl web --qr` prints.
struct WebAccess {
    // config.toml's web.enabled and web.port.
    bool enabled = false;
    int port = 0;

    // The access token, or why there is none.
    QString token;
    QString tokenError;

    // Where other devices open the page (what `tailscale serve` gives the
    // port), without the token; nullopt while it is only served here.
    std::optional<QString> address;

    // web.read_only: the page shows the panes but can't type into them.
    bool readOnly = false;

    // Whether there is a tailscale command to run (Put on Tailscale).
    bool tailscale = false;

    // What went wrong the last time the card asked Tailscale for something
    // (its own words, mostly), shown in the card; empty if nothing did.
    QString problem;
};

// What the card's buttons do. An empty one does nothing (screenshots).
struct WebAccessActions {
    // Turn On / Turn Off: web.enabled, and off also takes the page off the
    // tailnet.
    std::function<void()> turnOn;
    std::function<void()> turnOff;

    // Put on Tailscale: `tailscale serve --bg PORT`.
    std::function<void()> share;

    // Check Again: looks the address up anew.
    std::function<void()> checkAgain;
};

// A QR code drawn black on white, as large as fits the widget in whole
// device pixels per module, with the quiet zone scanners need.
class QrView : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(QrView)

public:
    explicit QrView(ctl::QrMatrix matrix, QWidget* parent = nullptr);
    ~QrView() override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    ctl::QrMatrix m_matrix;
};

// The Web Access card. Off: what the web client is, and Turn On. On and on
// the tailnet: the address as a QR code that opens the page signed in, the
// address, the token, Copy Link and Turn Off. On but only served here: Put
// on Tailscale (Check Again when Tailscale isn't installed) and Turn Off.
// access.problem is shown in whichever it is. Not shown yet; pass it to
// MainWindow::showOverlay.
Overlay* createWebAccessDialog(QWidget* window, const WebAccess& access, const WebAccessActions& actions);

// The card while Tailscale is being asked for something: only a message
// and Close.
Overlay* createWebAccessBusyDialog(QWidget* window, const QString& message);

// Asks Tailscale, without blocking, for the address it serves the web
// client's port at (ctl::servedAddress), and calls done once with the
// answer: nullopt if there is none, Tailscale isn't installed, or it
// doesn't answer within two seconds. Nothing is called if context is
// destroyed first.
void findTailnetAddress(QObject* context, int port, const std::function<void(std::optional<QString>)>& done);

// ctl::startServing without blocking: puts the web client's port on the
// tailnet unless it is there already (or something else is in its place),
// and calls done once with its address or a message for the user.
void putOnTailnet(QObject* context, int port, const std::function<void(const std::expected<QString, QString>&)>& done);

// ctl::stopServing without blocking: removes every forward to the web
// client's port from Tailscale's serve configuration, and calls done once
// with nullopt, or with a message for the user if one could not be removed.
void takeOffTailnet(QObject* context, int port, const std::function<void(const std::optional<QString>&)>& done);

} // namespace matute::client
