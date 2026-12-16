// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "ctl/qr_code.h"

#include <QString>
#include <QWidget>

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

// The Web Access card. Off: what the web client is, and a Turn On button
// (turnOn). On and on the tailnet: the address as a QR code that opens the
// page signed in, the address, the token and Copy Link. On but only served
// here: the `tailscale serve` command to run, and Check Again (checkAgain).
// Not shown yet; pass it to MainWindow::showOverlay.
Overlay* createWebAccessDialog(QWidget* window, const WebAccess& access, const std::function<void()>& turnOn, const std::function<void()>& checkAgain);

// Asks Tailscale, without blocking, for the address it serves the web
// client's port at (ctl::servedAddress), and calls done once with the
// answer: nullopt if there is none, Tailscale isn't installed, or it
// doesn't answer within two seconds. Nothing is called if context is
// destroyed first.
void findTailnetAddress(QObject* context, int port, const std::function<void(std::optional<QString>)>& done);

} // namespace matute::client
