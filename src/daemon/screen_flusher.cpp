// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/screen_flusher.h"

#include "common/logging.h"
#include "daemon/client_connection.h"
#include "daemon/pane.h"
#include "daemon/session.h"

#include <QTimer>

#include <algorithm>

namespace matute::daemon {

ScreenFlusher::ScreenFlusher(Session& session, QObject* parent)
    : QObject(parent)
    , m_session(session)
    , m_timer(new QTimer(this))
{
    m_timer->setInterval(kFlushIntervalMs);
    m_timer->setTimerType(Qt::PreciseTimer);
    connect(m_timer, &QTimer::timeout, this, &ScreenFlusher::onTick);
}

ScreenFlusher::~ScreenFlusher() = default;

void ScreenFlusher::addClient(ClientConnection* client, bool binary, Follow follow)
{
    Client* entry = findClient(client);

    if (entry == nullptr) {
        entry = &m_clients.emplace_back();
        entry->connection = client;

        // A drained socket gets the accumulated damage right away.
        connect(client, &ClientConnection::drained, this, [this] {
            schedule();
        });
    }

    // Also when the same connection attaches again: an attach always starts
    // with full snapshots (it may have reset its screens, or switched
    // encoding or role).
    entry->binary = binary;
    entry->follow = follow;
    entry->panes.clear();
    entry->watched.clear();
    entry->visible = follow == Follow::ActiveTab ? activeTabPanes() : std::set<protocol::PaneId>();

    for (const protocol::PaneId pane : entry->visible) {
        requireFull(*entry, pane);
    }

    // The attach response must reach the client before the first update.
    QTimer::singleShot(0, this, &ScreenFlusher::schedule);
}

void ScreenFlusher::removeClient(const ClientConnection* client)
{
    if (client != nullptr) {
        disconnect(client, &ClientConnection::drained, this, nullptr);
    }

    std::erase_if(m_clients, [client](const Client& entry) {
        return entry.connection == client;
    });
}

void ScreenFlusher::watch(const ClientConnection* client, const std::set<protocol::PaneId>& panes)
{
    Client* entry = findClient(client);

    if (entry == nullptr) {
        return;
    }

    entry->watched = panes;

    if (entry->follow == Follow::Watched) {
        // What it has of the panes it stops watching is of no use once it
        // watches them again: that starts with a full snapshot.
        std::erase_if(entry->panes, [&panes](const auto& item) {
            return !panes.contains(item.first);
        });

        entry->visible = panes;

        for (const protocol::PaneId pane : panes) {
            requireFull(*entry, pane);
        }
    } else {
        // The GUI keeps the screens of panes it stops seeing (their views
        // stay), so only a pane it wasn't seeing needs a full snapshot.
        const std::set<protocol::PaneId> visible = followedPanes(*entry);

        for (const protocol::PaneId pane : visible) {
            if (!entry->visible.contains(pane)) {
                requireFull(*entry, pane);
            }
        }

        entry->visible = visible;
    }

    // The answer to session.watch must reach the client before the snapshots.
    QTimer::singleShot(0, this, &ScreenFlusher::schedule);
}

void ScreenFlusher::paneTouched(protocol::PaneId pane)
{
    m_panes[pane].touched = true;

    // Panes nobody sees are snapshotted when someone does.
    if (anyoneSees(pane)) {
        schedule();
    }
}

void ScreenFlusher::setRenderHold(protocol::PaneId pane, bool held)
{
    PaneState& state = m_panes[pane];
    state.held = held;

    if (held) {
        state.heldSince.start();
    } else if (anyoneSees(pane)) {
        // The held frame is complete: send it now.
        state.touched = true;
        schedule();
    }
}

void ScreenFlusher::paneRemoved(protocol::PaneId pane)
{
    m_panes.erase(pane);

    for (Client& client : m_clients) {
        client.watched.erase(pane);
        client.visible.erase(pane);
        client.panes.erase(pane);
    }
}

void ScreenFlusher::updateVisibility()
{
    bool newlyVisible = false;

    for (Client& client : m_clients) {
        if (client.follow != Follow::ActiveTab) {
            continue;
        }

        const std::set<protocol::PaneId> visible = followedPanes(client);

        for (const protocol::PaneId pane : visible) {
            if (!client.visible.contains(pane)) {
                requireFull(client, pane);
                newlyVisible = true;
            }
        }

        client.visible = visible;
    }

    if (newlyVisible) {
        schedule();
    }
}

void ScreenFlusher::colorsChanged()
{
    for (Client& client : m_clients) {
        for (const protocol::PaneId pane : client.visible) {
            requireFull(client, pane);
        }
    }

    schedule();
}

void ScreenFlusher::schedule()
{
    if (m_timer->isActive()) {
        m_activity = true;
        return;
    }

    flush();
    m_timer->start();
}

void ScreenFlusher::onTick()
{
    if (m_activity) {
        flush();
    } else {
        m_timer->stop();
    }
}

void ScreenFlusher::requireFull(Client& client, protocol::PaneId pane)
{
    client.panes[pane].damage.full = true;

    // Take a fresh snapshot even if no output arrived.
    m_panes[pane].touched = true;
}

ScreenFlusher::Client* ScreenFlusher::findClient(const ClientConnection* connection)
{
    const auto found = std::ranges::find_if(m_clients, [connection](const Client& entry) {
        return entry.connection == connection;
    });

    return found == m_clients.end() ? nullptr : &*found;
}

bool ScreenFlusher::anyoneSees(protocol::PaneId pane) const
{
    return std::ranges::any_of(m_clients, [pane](const Client& client) {
        return client.visible.contains(pane);
    });
}

std::set<protocol::PaneId> ScreenFlusher::activeTabPanes() const
{
    const std::vector<protocol::PaneId> panes = m_session.panesOfTab(m_session.activeTab());
    return {panes.begin(), panes.end()};
}

std::set<protocol::PaneId> ScreenFlusher::followedPanes(const Client& client) const
{
    std::set<protocol::PaneId> panes = activeTabPanes();
    panes.insert(client.watched.begin(), client.watched.end());
    return panes;
}

bool ScreenFlusher::heldNow(const PaneState& state) const
{
    return state.held && state.heldSince.isValid() && state.heldSince.elapsed() < kRenderHoldTimeoutMs;
}

void ScreenFlusher::flush()
{
    m_activity = false;

    // A connection that went away without being removed has nothing to send to.
    std::erase_if(m_clients, [](const Client& client) {
        return client.connection.isNull();
    });

    // Nobody to send to: skip snapshots; attaching starts with full ones.
    if (m_clients.empty()) {
        return;
    }

    std::set<protocol::PaneId> seen;

    for (const Client& client : m_clients) {
        seen.insert(client.visible.begin(), client.visible.end());
    }

    for (const protocol::PaneId id : seen) {
        Pane* pane = m_session.pane(id);

        // Looked up only for live panes: a removed pane's state is gone for good.
        if (pane == nullptr) {
            continue;
        }

        PaneState& state = m_panes[id];

        if (state.touched) {
            // Keep ticking so the hold's safety timeout is noticed.
            if (heldNow(state)) {
                m_activity = true;
                continue;
            }

            // One snapshot per pane, whose changed rows every client that
            // sees the pane adds to what it is still owed.
            state.collected.clear();
            pane->terminal().collectDamage(state.collected);
            state.touched = false;

            for (Client& client : m_clients) {
                if (client.visible.contains(id)) {
                    ClientPane& owed = client.panes[id];
                    owed.damage.merge(state.collected);
                    owed.unsent = true;
                }
            }
        }

        for (Client& client : m_clients) {
            if (!client.visible.contains(id) || client.connection->congested()) {
                continue;
            }

            ClientPane& owed = client.panes[id];

            if (!owed.unsent) {
                continue;
            }

            // Too soon after a mirror's last one: the timer keeps ticking,
            // and what goes out then is the state as of then.
            if (client.follow == Follow::Watched && owed.sinceSent.isValid() && owed.sinceSent.elapsed() < kMirrorIntervalMs) {
                m_activity = true;
                continue;
            }

            send(client, *pane, owed);
        }
    }
}

void ScreenFlusher::send(Client& client, Pane& pane, ClientPane& state)
{
    protocol::ScreenUpdate update;
    pane.terminal().buildUpdate(state.damage, update);

    const Header header{
        update.cols,
        update.rows,
        update.historyRows,
        update.historyDropped,
        update.cursor,
        update.modes,
        update.colors,
    };

    const bool headerChanged = !state.sent || *state.sent != header;
    state.unsent = false;
    state.damage.clear();

    if (!update.full && update.lines.empty() && !headerChanged) {
        return;
    }

    // Colors only go out with full updates or when they changed.
    if (!update.full && state.sent && state.sent->colors == update.colors) {
        update.colors.reset();
    }

    update.pane = pane.id();
    update.seq = ++state.seq;
    state.sent = header;
    state.sinceSent.start();

    if (client.binary) {
        client.connection->sendBinary(update.toBinary());
    } else {
        client.connection->sendNotification(protocol::method::kScreenUpdate, update.toJson());
    }
}

} // namespace matute::daemon
