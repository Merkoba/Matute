// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "daemon/vt_terminal.h"
#include "protocol/messages.h"
#include "protocol/screen.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

#include <map>
#include <optional>
#include <set>

class QTimer;

namespace matute::daemon {

class ClientConnection;
class Pane;
class Session;

// Sends screen.update notifications to the attached client
// (docs/architecture.md §2.5). The first change after idle goes out at once;
// under sustained output there is at most one update per pane per
// kFlushIntervalMs, carrying only the latest state. Only panes of the active
// tab are sent. While the client is backpressured, damage accumulates and the
// union goes out once it drains. Panes in synchronized output (mode 2026) are
// held for up to kRenderHoldTimeoutMs.
class ScreenFlusher : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ScreenFlusher)

public:
    static constexpr int kFlushIntervalMs = 16;
    static constexpr int kRenderHoldTimeoutMs = 1000;

    explicit ScreenFlusher(Session& session, QObject* parent = nullptr);
    ~ScreenFlusher() override;

    // The client that receives updates, or nullptr, and whether it wants
    // binary (kind 0x02) updates instead of JSON notifications. Every visible
    // pane's next update after this call is a full snapshot (also when the
    // same client attaches again); it is sent on the next event loop turn
    // (after the attach response).
    void setClient(ClientConnection* client, bool binary = false);

    // A pane's terminal contents (or size) changed.
    void paneTouched(protocol::PaneId pane);

    // Synchronized output started or ended in a pane.
    void setRenderHold(protocol::PaneId pane, bool held);

    void paneRemoved(protocol::PaneId pane);

    // The layout changed: panes that became visible get a full snapshot.
    void updateVisibility();

    // The default colors or the palette changed (a new theme): every cell's
    // resolved colors may differ, so the visible panes get a full snapshot
    // now and the hidden ones when they show.
    void colorsChanged();

private:
    // What the client last received besides rows; an update with no rows is
    // only sent when this changed.
    struct Header {
        std::uint16_t cols = 0;
        std::uint16_t rows = 0;
        std::uint32_t historyRows = 0;
        std::uint64_t historyDropped = 0;
        protocol::Cursor cursor;
        protocol::Modes modes;
        std::optional<protocol::ScreenColors> colors;

        friend bool operator==(const Header&, const Header&) = default;
    };

    struct PaneState {
        ScreenDamage damage;

        // Output arrived since the last render snapshot.
        bool touched = false;

        // A snapshot was taken that the client hasn't been sent yet.
        bool unsent = false;

        bool held = false;
        QElapsedTimer heldSince;
        std::uint64_t seq = 0;
        std::optional<Header> sent;
    };

    // Flushes now if idle, otherwise lets the running timer pick it up.
    void schedule();

    void flush();
    void onTick();

    // Marks a pane so its next update is a full snapshot.
    void requireFull(protocol::PaneId pane);

    // Sends the pane's update if anything the client sees changed.
    void send(Pane& pane, PaneState& state);

    [[nodiscard]] bool heldNow(const PaneState& state) const;

    Session& m_session;
    QPointer<ClientConnection> m_client;
    bool m_binary = false;
    QTimer* m_timer;
    std::map<protocol::PaneId, PaneState> m_panes;
    std::set<protocol::PaneId> m_visible;

    // Something happened since the last flush (keeps the timer running).
    bool m_activity = false;
};

} // namespace matute::daemon
