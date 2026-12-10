// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"

#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <map>
#include <set>

namespace matute::client {

// Desktop notifications, at most one per pane (a newer one replaces it).
// Which events notify, and when, is MainWindow's policy; this class only
// shows, withdraws and reports clicks. The D-Bus side is DbusNotifier; tests
// substitute a fake by overriding send/close.
class Notifier : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Notifier)

public:
    explicit Notifier(QObject* parent = nullptr);
    ~Notifier() override;

    // Shows the pane's notification, replacing the one it already has.
    void show(protocol::PaneId pane, const QString& summary, const QString& body);

    // Withdraws the pane's notification, if it has one.
    void withdraw(protocol::PaneId pane);

    // Panes with a notification on screen (or on its way there).
    [[nodiscard]] std::set<protocol::PaneId> shownPanes() const;

Q_SIGNALS:
    // The user clicked a pane's notification. token is the xdg-activation
    // token the server sent with it (empty if it sent none).
    void activated(matute::protocol::PaneId pane, const QString& token);

protected:
    using SentCallback = std::function<void(std::uint32_t id)>;

    // Sends a notification (replacing replacesId if non-zero) and reports its
    // server id later through sent (0: failed).
    virtual void send(std::uint32_t replacesId, const QString& summary, const QString& body, SentCallback sent) = 0;
    virtual void close(std::uint32_t id) = 0;

    // Server signals (notification spec 1.2): the activation token arrives
    // before the action.
    void handleActivationToken(std::uint32_t id, const QString& token);
    void handleActionInvoked(std::uint32_t id, const QString& action);
    void handleClosed(std::uint32_t id);

private:
    struct Entry {
        // 0 while the server has not answered yet.
        std::uint32_t id = 0;

        // Withdrawn before the server answered: close it when it does.
        bool withdrawn = false;

        // Notify calls still waiting for the server's answer.
        int pending = 0;
    };

    std::map<protocol::PaneId, Entry> m_entries;
    std::map<std::uint32_t, QString> m_tokens;
};

// org.freedesktop.Notifications over the session bus (QtDBus): actions
// ["default", "Show"], hint desktop-entry = com.merkoba.Matute, markup
// escaped when the server renders body markup.
class DbusNotifier : public Notifier {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(DbusNotifier)

public:
    explicit DbusNotifier(QObject* parent = nullptr);
    ~DbusNotifier() override;

protected:
    void send(std::uint32_t replacesId, const QString& summary, const QString& body, SentCallback sent) override;
    void close(std::uint32_t id) override;

private Q_SLOTS:
    // Connected by name through QDBusConnection::connect.
    void onActionInvoked(uint id, const QString& action);
    void onActivationToken(uint id, const QString& token);
    void onNotificationClosed(uint id, uint reason);

private:
    // Whether the server renders body markup (then untrusted text is escaped).
    // Assumed until GetCapabilities answers.
    bool m_bodyMarkup = true;

    // The Notify app_icon: the theme icon name when installed, otherwise the
    // path of a cached copy of the built-in icon (see appIconForNotifications).
    QString m_appIcon;
};

} // namespace matute::client
