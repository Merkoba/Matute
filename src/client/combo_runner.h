// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/combo.h"
#include "protocol/rpc.h"

#include <QObject>

#include <functional>
#include <vector>

class QTimer;

namespace matute::client {

class DaemonClient;

// Runs the steps of a combo (config/combo.h) one after the other, each once
// the one before it has taken effect: a step such as new-subtab only asks
// the daemon, and the next one (run claude) is meant for the pane that
// comes back. One combo at a time: starting another drops what is left of
// the first.
class ComboRunner : public QObject {
    Q_OBJECT

public:
    // Runs one step (never a Wait: those are the runner's own).
    using Executor = std::function<void(const config::ComboStep&)>;

    ComboRunner(DaemonClient* daemon, Executor executor, QObject* parent = nullptr);

    void start(std::vector<config::ComboStep> steps);

    // Drops the steps not run yet.
    void cancel();

    [[nodiscard]] bool running() const { return m_next < m_steps.size(); }

private:
    void runNext();

    // Goes on to the next step once the daemon has answered everything the
    // last one asked for.
    void settle();

    DaemonClient* m_daemon;
    Executor m_executor;
    QTimer* m_waitTimer;
    std::vector<config::ComboStep> m_steps;
    std::size_t m_next = 0;

    // Counts the combos started, so a reply meant for a dropped one is told
    // apart.
    quint64 m_generation = 0;

    // Round trips spent settling the current step.
    int m_rounds = 0;
};

} // namespace matute::client
