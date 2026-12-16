// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/web_address.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

namespace matute::ctl {

namespace {

// Tailscale's answer is local and immediate; this only bounds a stuck one.
constexpr int kTailscaleTimeoutMs = 2000;

// Far more than a serve configuration ever is.
constexpr qsizetype kMaxStatusBytes = qsizetype{1024} * 1024;

// True if a handler's "Proxy" target is this computer's port.
bool forwardsTo(const QString& proxy, int port)
{
    // Tailscale writes "http://127.0.0.1:7717"; a bare port or host:port
    // were accepted by older versions.
    const QUrl url(proxy.contains(QLatin1String("://")) ? proxy : QStringLiteral("http://") + proxy);
    const QString host = url.host();
    const bool local = host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost") || host == QLatin1String("::1");
    return url.isValid() && local && url.port() == port;
}

} // namespace

std::optional<QString> servedAddress(QByteArrayView serveStatusJson, int port)
{
    if (serveStatusJson.size() > kMaxStatusBytes) {
        return std::nullopt;
    }

    // {"Web": {"machine.tailnet.ts.net:443": {"Handlers": {"/": {"Proxy": "http://127.0.0.1:7717"}}}}}
    const QJsonObject web = QJsonDocument::fromJson(serveStatusJson.toByteArray()).object().value(QLatin1String("Web")).toObject();

    for (auto site = web.constBegin(); site != web.constEnd(); ++site) {
        const QJsonObject handlers = site.value().toObject().value(QLatin1String("Handlers")).toObject();

        for (auto handler = handlers.constBegin(); handler != handlers.constEnd(); ++handler) {
            if (!forwardsTo(handler.value().toObject().value(QLatin1String("Proxy")).toString(), port)) {
                continue;
            }

            // "host:443" is the default https port and is left out.
            QString host = site.key();

            if (host.endsWith(QLatin1String(":443"))) {
                host.chop(4);
            }

            return pageAddress(QStringLiteral("https://") + host + handler.key());
        }
    }

    return std::nullopt;
}

std::optional<QString> tailnetAddress(int port)
{
    const QString tailscale = QStandardPaths::findExecutable(QStringLiteral("tailscale"));

    if (tailscale.isEmpty()) {
        return std::nullopt;
    }

    QProcess process;
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(tailscale, {QStringLiteral("serve"), QStringLiteral("status"), QStringLiteral("--json")}, QIODevice::ReadOnly);

    if (!process.waitForFinished(kTailscaleTimeoutMs)) {
        process.kill();
        process.waitForFinished(kTailscaleTimeoutMs);
        return std::nullopt;
    }

    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        return std::nullopt;
    }

    return servedAddress(process.readAllStandardOutput(), port);
}

std::optional<QString> pageAddress(const QString& given)
{
    const QUrl url(given.trimmed(), QUrl::StrictMode);
    const bool web = url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https");

    if (!url.isValid() || !web || url.host().isEmpty() || url.hasQuery() || url.hasFragment() || !url.userInfo().isEmpty()) {
        return std::nullopt;
    }

    QString address = url.toString(QUrl::FullyEncoded);

    while (address.endsWith(QLatin1Char('/'))) {
        address.chop(1);
    }

    return address;
}

} // namespace matute::ctl
