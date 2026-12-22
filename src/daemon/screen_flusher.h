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
#include <vector>

class QTimer;

namespace matute::daemon {

class ClientConnection;
class Pane;
class Session;

// Sends screen.update notifications to the attached clients
// (docs/architecture.md §2.5). The first change after idle goes out at once;
// under sustained output there is at most one update per pane per
// kFlushIntervalMs, carrying only the latest state. Each client is sent the
// panes it sees: the active tab's for the GUI (plus any it asked for with
// session.watch, the tab peek's), the ones it asked for with session.watch
// for a mirror. While a client is backpressured, its damage
// accumulates and the union goes out once it drains; the other clients are
// not held back. Panes in synchronized output (mode 2026) are held for up to
// kRenderHoldTimeoutMs.
class ScreenFlusher : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ScreenFlusher)

public:
    static constexpr int kFlushIntervalMs = 16;
    static constexpr int kRenderHoldTimeoutMs = 1000;

    // A mirror gets at most one update per pane in this long. Its updates
    // are JSON, which costs this loop several times what the GUI's binary
    // ones do (docs/protocol.md §5.3), and they cross a network to a phone:
    // 20 a second is plenty there, and leaves the loop to the PTYs and the
    // GUI when a watched pane floods.
    static constexpr int kMirrorIntervalMs = 50;

    explicit ScreenFlusher(Session& session, QObject* parent = nullptr);
    ~ScreenFlusher() override;

    // Which panes a client is sent.
    enum class Follow {
        // The panes of the active tab, plus the ones named with watch() (the GUI).
        ActiveTab,

        // The panes named with watch() (a mirror); none until then.
        Watched,
    };

    // Starts sending to a client, as binary (kind 0x02) updates or JSON
    // notifications. The next update of every pane it sees is a full
    // snapshot (also when the same client is added again); it is sent on the
    // next event loop turn (after the attach response).
    void addClient(ClientConnection* client, bool binary, Follow follow);

    // Stops sending to a client and forgets what it was sent.
    void removeClient(const ClientConnection* client);

    // The panes a client sees from now on besides what it follows. For a
    // Follow::Watched client each one's next update is a full snapshot, also
    // when it was watched before; a Follow::ActiveTab client gets one only for
    // panes it wasn't seeing already. Sent on the next event loop turn (after
    // the response to the request).
    void watch(const ClientConnection* client, const std::set<protocol::PaneId>& panes);

    // A pane's terminal contents (or size) changed.
    void paneTouched(protocol::PaneId pane);

    // Synchronized output started or ended in a pane.
    void setRenderHold(protocol::PaneId pane, bool held);

    void paneRemoved(protocol::PaneId pane);

    // The layout changed: panes that became visible to a client that
    // follows the active tab get a full snapshot.
    void updateVisibility();

    // The default colors or the palette changed (a new theme): every cell's
    // resolved colors may differ, so the panes clients see get a full
    // snapshot now and the others when they show.
    void colorsChanged();

private:
    // What a client last received besides rows; an update with no rows is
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

    // A pane's state, whoever sees it.
    struct PaneState {
        // Output arrived since the last render snapshot.
        bool touched = false;

        bool held = false;
        QElapsedTimer heldSince;

        // The rows the last snapshot found changed. Kept between snapshots
        // for its row count, which is how a resize is noticed.
        ScreenDamage collected;
    };

    // What one client has of one pane.
    struct ClientPane {
        ScreenDamage damage;

        // A snapshot was taken that the client hasn't been sent yet.
        bool unsent = false;

        std::uint64_t seq = 0;
        std::optional<Header> sent;

        // Since the last update went out (invalid: none yet).
        QElapsedTimer sinceSent;
    };

    struct Client {
        QPointer<ClientConnection> connection;
        bool binary = false;
        Follow follow = Follow::ActiveTab;

        // Named with watch().
        std::set<protocol::PaneId> watched;

        std::set<protocol::PaneId> visible;
        std::map<protocol::PaneId, ClientPane> panes;
    };

    // Flushes now if idle, otherwise lets the running timer pick it up.
    void schedule();

    void flush();
    void onTick();

    // Marks a pane so a client's next update of it is a full snapshot.
    void requireFull(Client& client, protocol::PaneId pane);

    // Sends the pane's update if anything the client sees changed.
    void send(Client& client, Pane& pane, ClientPane& state);

    [[nodiscard]] Client* findClient(const ClientConnection* connection);
    [[nodiscard]] bool anyoneSees(protocol::PaneId pane) const;
    [[nodiscard]] std::set<protocol::PaneId> activeTabPanes() const;

    // What a Follow::ActiveTab client sees: the active tab's panes and the
    // ones it watches.
    [[nodiscard]] std::set<protocol::PaneId> followedPanes(const Client& client) const;

    // Brings what a client following the active tab sees up to date with
    // followedPanes. The GUI keeps the screens of panes it stops seeing
    // (their views stay), so only a pane it wasn't seeing needs a full
    // snapshot. True if there is such a pane.
    bool updateFollowed(Client& client);

    [[nodiscard]] bool heldNow(const PaneState& state) const;

    Session& m_session;
    std::vector<Client> m_clients;
    QTimer* m_timer;
    std::map<protocol::PaneId, PaneState> m_panes;

    // Something happened since the last flush (keeps the timer running).
    bool m_activity = false;
};

} // namespace matute::daemon
