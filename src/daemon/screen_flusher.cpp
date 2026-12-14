// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/screen_flusher.h"

#include "common/logging.h"
#include "daemon/client_connection.h"
#include "daemon/pane.h"
#include "daemon/session.h"

#include <QTimer>

namespace matute::daemon {

ScreenFlusher::ScreenFlusher(Session& session, QObject* parent)
    : QObject(parent)
    , m_session(session)
    , m_timer(new QTimer(this))
{
    m_timer->setInterval(kFlushIntervalMs);
    m_timer->setTimerType(Qt::PreciseTimer);
    connect(m_timer, &QTimer::timeout, this, &ScreenFlusher::onTick);
    updateVisibility();
}

ScreenFlusher::~ScreenFlusher() = default;

void ScreenFlusher::setClient(ClientConnection* client, bool binary)
{
    m_binary = binary;

    if (m_client != client) {
        if (m_client) {
            disconnect(m_client, &ClientConnection::drained, this, nullptr);
        }

        m_client = client;

        // A drained socket gets the accumulated damage right away.
        if (client != nullptr) {
            connect(client, &ClientConnection::drained, this, [this] {
                schedule();
            });
        }
    }

    if (client == nullptr) {
        return;
    }

    // Also when the same connection attaches again: an attach always starts
    // with full snapshots (it may have reset its screens, or switched encoding).
    for (auto& [id, state] : m_panes) {
        state.sent.reset();
    }

    for (const protocol::PaneId pane : m_visible) {
        requireFull(pane);
    }

    // The attach response must reach the client before the first update.
    QTimer::singleShot(0, this, &ScreenFlusher::schedule);
}

void ScreenFlusher::paneTouched(protocol::PaneId pane)
{
    m_panes[pane].touched = true;

    // Hidden panes are snapshotted when their tab becomes visible.
    if (m_visible.contains(pane)) {
        schedule();
    }
}

void ScreenFlusher::setRenderHold(protocol::PaneId pane, bool held)
{
    PaneState& state = m_panes[pane];
    state.held = held;

    if (held) {
        state.heldSince.start();
    } else if (m_visible.contains(pane)) {
        // The held frame is complete: send it now.
        state.touched = true;
        schedule();
    }
}

void ScreenFlusher::paneRemoved(protocol::PaneId pane)
{
    m_panes.erase(pane);
    m_visible.erase(pane);
}

void ScreenFlusher::updateVisibility()
{
    const std::vector<protocol::PaneId> panes = m_session.panesOfTab(m_session.activeTab());
    const std::set<protocol::PaneId> visible(panes.begin(), panes.end());
    bool newlyVisible = false;

    for (const protocol::PaneId pane : visible) {
        if (!m_visible.contains(pane)) {
            requireFull(pane);
            newlyVisible = true;
        }
    }

    m_visible = visible;

    if (newlyVisible) {
        schedule();
    }
}

void ScreenFlusher::colorsChanged()
{
    for (const protocol::PaneId pane : m_visible) {
        requireFull(pane);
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

void ScreenFlusher::requireFull(protocol::PaneId pane)
{
    PaneState& state = m_panes[pane];
    state.damage.full = true;

    // Take a fresh snapshot even if no output arrived.
    state.touched = true;
}

bool ScreenFlusher::heldNow(const PaneState& state) const
{
    return state.held && state.heldSince.isValid() && state.heldSince.elapsed() < kRenderHoldTimeoutMs;
}

void ScreenFlusher::flush()
{
    m_activity = false;

    // Nobody to send to: skip snapshots; attaching starts with full ones.
    if (!m_client) {
        return;
    }

    const bool canSend = !m_client->congested();

    for (const protocol::PaneId id : m_visible) {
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

            pane->terminal().collectDamage(state.damage);
            state.touched = false;
            state.unsent = true;
        }

        if (canSend && state.unsent) {
            send(*pane, state);
        }
    }
}

void ScreenFlusher::send(Pane& pane, PaneState& state)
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

    if (m_binary) {
        m_client->sendBinary(update.toBinary());
    } else {
        m_client->sendNotification(protocol::method::kScreenUpdate, update.toJson());
    }
}

} // namespace matute::daemon
