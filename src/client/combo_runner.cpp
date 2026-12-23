// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/combo_runner.h"

#include "client/daemon_client.h"
#include "protocol/messages.h"

#include <QJsonObject>
#include <QPointer>
#include <QTimer>

#include <utility>

namespace matute::client {

namespace {

// Round trips a step may take to settle before the combo goes on anyway
// (something else, like a pane being resized, keeps sending requests).
constexpr int kMaxSettleRounds = 8;

} // namespace

ComboRunner::ComboRunner(DaemonClient* daemon, Executor executor, QObject* parent)
    : QObject(parent)
    , m_daemon(daemon)
    , m_executor(std::move(executor))
    , m_waitTimer(new QTimer(this))
{
    m_waitTimer->setSingleShot(true);
    connect(m_waitTimer, &QTimer::timeout, this, &ComboRunner::runNext);
}

void ComboRunner::start(std::vector<config::ComboStep> steps)
{
    cancel();
    m_steps = std::move(steps);
    runNext();
}

void ComboRunner::cancel()
{
    ++m_generation;
    m_waitTimer->stop();
    m_steps.clear();
    m_next = 0;
}

void ComboRunner::runNext()
{
    if (!running()) {
        cancel();
        return;
    }

    // A copy: the step may start another combo, or change the settings.
    const config::ComboStep step = m_steps.at(m_next++);
    const quint64 generation = m_generation;

    if (step.kind == config::ComboStep::Kind::Wait) {
        m_waitTimer->start(step.waitMs);
        return;
    }

    m_executor(step);

    // The step cancelled this combo, or started another.
    if (generation != m_generation) {
        return;
    }

    m_rounds = 0;
    settle();
}

void ComboRunner::settle()
{
    // A request of no consequence as a marker: the daemon answers in order
    // and sends a layout change before the reply to what caused it, so when
    // this reply is here, so is everything the step's own requests did. A
    // step may ask again from a reply (closing a tab asks what runs in it
    // first), so the marker is repeated until a round trip goes by with no
    // other request sent.
    const protocol::RpcId sent = m_daemon->requestsSent();

    m_daemon->request(protocol::method::kSessionList, QJsonObject{}, [this, alive = QPointer<ComboRunner>(this), generation = m_generation, sent](const DaemonClient::Reply& reply) {
        if (alive.isNull() || generation != m_generation) {
            return;
        }

        // No session to run the rest in.
        if (!reply) {
            cancel();
            return;
        }

        if (m_daemon->requestsSent() == sent + 1 || ++m_rounds >= kMaxSettleRounds) {
            runNext();
        } else {
            settle();
        }
    });
}

} // namespace matute::client
