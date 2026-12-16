// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/notifier.h"

#include "client/theme.h"
#include "common/logging.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVariantMap>

namespace matute::client {

namespace {

const QString kService = QStringLiteral("org.freedesktop.Notifications");
const QString kPath = QStringLiteral("/org/freedesktop/Notifications");
const QString kInterface = QStringLiteral("org.freedesktop.Notifications");

// The spec's "default" action is the click on the notification itself.
const QString kDefaultAction = QStringLiteral("default");

QDBusMessage notificationsCall(const QString& method)
{
    return QDBusMessage::createMethodCall(kService, kPath, kInterface, method);
}

// The app_icon for Notify. An installed build has the icon in the hicolor
// theme, so the name is enough (and follows the user's icon theme). A build
// run from the tree has no installed icon, so the server would show a generic
// one; the built-in 256 px icon is then copied to the cache directory and sent
// as an absolute path, which the notification spec also accepts.
QString appIconForNotifications()
{
    QString name = QGuiApplication::desktopFileName();

    if (QIcon::hasThemeIcon(name)) {
        return name;
    }

    QFile source(QStringLiteral(":/app/app-icon.png"));

    if (!source.open(QIODevice::ReadOnly)) {
        return name;
    }

    const QByteArray bytes = source.readAll();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);

    // No usable cache directory (no HOME): a path would resolve to the root.
    if (dir.isEmpty()) {
        return name;
    }

    QString path = dir + QStringLiteral("/notification-icon.png");

    // Rewritten only when missing or stale, so a running server never sees a
    // half-written file (QSaveFile also renames into place atomically).
    QFile existing(path);

    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == bytes) {
        return path;
    }

    QSaveFile out(path);

    if (!QDir().mkpath(dir) || !out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        qCWarning(lcUi) << "could not cache the notification icon at" << path;
        return name;
    }

    return path;
}

} // namespace

Notifier::Notifier(QObject* parent)
    : QObject(parent)
{
}

Notifier::~Notifier() = default;

void Notifier::show(protocol::PaneId pane, const QString& summary, const QString& body)
{
    Entry& entry = m_entries[pane];
    entry.withdrawn = false;
    ++entry.pending;

    // The id may still be unknown; the newer notification then simply comes
    // as a separate one and the older one is closed when its id arrives.
    const std::uint32_t replaces = entry.id;
    QPointer<Notifier> self(this);

    send(replaces, summary, body, [self, pane](std::uint32_t id) {
        // Resolved once: the QPointer stays the "still alive?" check, and the
        // plain pointer is provably non-null for the rest (GCC 16 at -O3 warns
        // on every repeated self-> otherwise).
        Notifier* notifier = self.data();

        if (notifier == nullptr) {
            return;
        }

        const auto found = notifier->m_entries.find(pane);

        if (found == notifier->m_entries.end()) {
            return;
        }

        Entry& current = found->second;
        --current.pending;

        // Nothing was shown: forget the pane unless something is (or may be).
        if (id == 0) {
            if (current.id == 0 && current.pending <= 0) {
                notifier->m_entries.erase(found);
            }

            return;
        }

        const std::uint32_t replaced = current.id != id ? current.id : 0;
        const bool withdrawn = current.withdrawn;
        current.id = id;

        if (withdrawn) {
            notifier->m_entries.erase(found);
        }

        // Last, with the map no longer in use: close() may report back.
        if (replaced != 0) {
            notifier->close(replaced);
        }

        if (withdrawn) {
            notifier->close(id);
        }
    });
}

void Notifier::withdraw(protocol::PaneId pane)
{
    const auto found = m_entries.find(pane);

    if (found == m_entries.end()) {
        return;
    }

    if (found->second.id == 0) {
        found->second.withdrawn = true;
        return;
    }

    const std::uint32_t id = found->second.id;
    m_tokens.erase(id);
    m_entries.erase(found);
    close(id);
}

std::set<protocol::PaneId> Notifier::shownPanes() const
{
    std::set<protocol::PaneId> out;

    for (const auto& [pane, entry] : m_entries) {
        if (!entry.withdrawn) {
            out.insert(pane);
        }
    }

    return out;
}

void Notifier::handleActivationToken(std::uint32_t id, const QString& token)
{
    m_tokens[id] = token;
}

void Notifier::handleActionInvoked(std::uint32_t id, const QString& action)
{
    const QString token = m_tokens.contains(id) ? m_tokens.at(id) : QString();
    m_tokens.erase(id);

    if (action != kDefaultAction) {
        return;
    }

    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (it->second.id == id) {
            const protocol::PaneId pane = it->first;
            m_entries.erase(it);
            Q_EMIT activated(pane, token);
            return;
        }
    }
}

void Notifier::handleClosed(std::uint32_t id)
{
    m_tokens.erase(id);

    std::erase_if(m_entries, [id](const auto& entry) {
        return entry.second.id == id;
    });
}

DbusNotifier::DbusNotifier(QObject* parent)
    : Notifier(parent)
    , m_appIcon(appIconForNotifications())
{
    QDBusConnection bus = QDBusConnection::sessionBus();

    if (!bus.isConnected()) {
        qCWarning(lcUi) << "no D-Bus session bus: desktop notifications are off";
        return;
    }

    // Old-style string signatures: QtDBus matches the D-Bus signal by name.
    bus.connect(kService, kPath, kInterface, QStringLiteral("ActionInvoked"), this, SLOT(onActionInvoked(uint, QString)));
    bus.connect(kService, kPath, kInterface, QStringLiteral("ActivationToken"), this, SLOT(onActivationToken(uint, QString)));
    bus.connect(kService, kPath, kInterface, QStringLiteral("NotificationClosed"), this, SLOT(onNotificationClosed(uint, uint)));

    // Escape only where markup is rendered; elsewhere "&amp;" would show as is.
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(notificationsCall(QStringLiteral("GetCapabilities"))), this);

    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* call) {
        const QDBusPendingReply<QStringList> reply = *call;

        if (!reply.isError()) {
            m_bodyMarkup = reply.value().contains(QStringLiteral("body-markup"));
        }

        call->deleteLater();
    });
}

DbusNotifier::~DbusNotifier() = default;

void DbusNotifier::send(std::uint32_t replacesId, const QString& summary, const QString& body, SentCallback sent)
{
    QDBusMessage call = notificationsCall(QStringLiteral("Notify"));

    QVariantMap hints{
        {QStringLiteral("desktop-entry"), QGuiApplication::desktopFileName()},
        {QStringLiteral("urgency"), QVariant::fromValue(static_cast<uchar>(1))},
    };

    // notifications.sound = false: a spec hint, which servers may ignore.
    if (!theme::settings().notificationSound) {
        hints.insert(QStringLiteral("suppress-sound"), true);
    }

    call << QGuiApplication::applicationDisplayName() << replacesId << m_appIcon << summary
         << (m_bodyMarkup ? body.toHtmlEscaped() : body) << QStringList{QStringLiteral("default"), QStringLiteral("Show")} << hints
         << -1;

    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);

    connect(watcher, &QDBusPendingCallWatcher::finished, this, [sent = std::move(sent)](QDBusPendingCallWatcher* reply) {
        const QDBusPendingReply<uint> result = *reply;

        if (result.isError()) {
            qCWarning(lcUi) << "desktop notification failed:" << result.error().message();
        }

        sent(result.isError() ? 0 : result.value());
        reply->deleteLater();
    });
}

void DbusNotifier::close(std::uint32_t id)
{
    QDBusMessage call = notificationsCall(QStringLiteral("CloseNotification"));
    call << id;
    QDBusConnection::sessionBus().asyncCall(call);
}

void DbusNotifier::onActionInvoked(uint id, const QString& action)
{
    handleActionInvoked(id, action);
}

void DbusNotifier::onActivationToken(uint id, const QString& token)
{
    handleActivationToken(id, token);
}

void DbusNotifier::onNotificationClosed(uint id, uint /*reason*/)
{
    handleClosed(id);
}

} // namespace matute::client
