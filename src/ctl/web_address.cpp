// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/web_address.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>

namespace matute::ctl {

namespace {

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

// One handler of the serve configuration: where it is, and its "Proxy"
// target (empty for the ones that serve files or text).
struct Handler {
    ServeForward at;
    QString proxy;
};

// The output of `tailscale serve status --json` as an object; empty if it
// is too large or isn't one.
QJsonObject statusObject(QByteArrayView serveStatusJson)
{
    if (serveStatusJson.size() > kMaxStatusBytes) {
        return {};
    }

    return QJsonDocument::fromJson(serveStatusJson.toByteArray()).object();
}

// The "host:port" sites Tailscale Funnel opens to the internet:
// {"AllowFunnel": {"machine.tailnet.ts.net:443": true}}.
QStringList funnelSites(const QJsonObject& root)
{
    QStringList out;
    const QJsonObject funnel = root.value(QLatin1String("AllowFunnel")).toObject();

    for (auto site = funnel.constBegin(); site != funnel.constEnd(); ++site) {
        if (site.value().toBool()) {
            out.append(site.key());
        }
    }

    return out;
}

// Every web handler in `tailscale serve status --json`.
std::vector<Handler> handlers(QByteArrayView serveStatusJson)
{
    std::vector<Handler> out;

    // {"TCP": {"443": {"HTTPS": true}},
    //  "Web": {"machine.tailnet.ts.net:443": {"Handlers": {"/": {"Proxy": "http://127.0.0.1:7717"}}}}}
    const QJsonObject root = statusObject(serveStatusJson);
    const QJsonObject tcp = root.value(QLatin1String("TCP")).toObject();
    const QJsonObject web = root.value(QLatin1String("Web")).toObject();

    for (auto site = web.constBegin(); site != web.constEnd(); ++site) {
        // "host:port"; the port is always written.
        const QString key = site.key();
        const qsizetype colon = key.lastIndexOf(QLatin1Char(':'));
        bool numeric = false;
        const int sitePort = colon > 0 ? key.mid(colon + 1).toInt(&numeric) : 0;

        if (!numeric || sitePort < 1 || sitePort > 65535) {
            continue;
        }

        const bool plain = tcp.value(QString::number(sitePort)).toObject().value(QLatin1String("HTTP")).toBool();
        const QJsonObject paths = site.value().toObject().value(QLatin1String("Handlers")).toObject();

        for (auto handler = paths.constBegin(); handler != paths.constEnd(); ++handler) {
            if (!handler.key().startsWith(QLatin1Char('/'))) {
                continue;
            }

            out.push_back(Handler{
                .at = ServeForward{.host = key.left(colon), .port = sitePort, .path = handler.key(), .https = !plain},
                .proxy = handler.value().toObject().value(QLatin1String("Proxy")).toString(),
            });
        }
    }

    return out;
}

// Runs tailscale and waits for it, for at most timeoutMs.
TailscaleRun runTailscale(const QString& program, const QStringList& arguments, int timeoutMs)
{
    QProcess process;
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(program, arguments, QIODevice::ReadOnly);
    const bool finished = process.waitForFinished(timeoutMs);
    const bool timedOut = !finished && process.error() == QProcess::Timedout;

    if (!finished) {
        process.kill();
        process.waitForFinished(kServeStatusTimeoutMs);
    }

    TailscaleRun ran;
    ran.ok = finished && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    ran.timedOut = timedOut;
    ran.output = process.readAllStandardOutput();
    ran.said = ran.output + process.readAllStandardError();
    return ran;
}

} // namespace

std::vector<ServeForward> serveForwards(QByteArrayView serveStatusJson, int port)
{
    std::vector<ServeForward> out;

    for (const Handler& handler : handlers(serveStatusJson)) {
        if (forwardsTo(handler.proxy, port)) {
            out.push_back(handler.at);
        }
    }

    return out;
}

bool serveRootTaken(QByteArrayView serveStatusJson, int port)
{
    return std::ranges::any_of(handlers(serveStatusJson), [port](const Handler& handler) {
        return handler.at.https && handler.at.port == 443 && handler.at.path == QLatin1String("/") && !forwardsTo(handler.proxy, port);
    });
}

std::optional<QString> servedAddress(QByteArrayView serveStatusJson, int port)
{
    const QStringList funneled = funnelSites(statusObject(serveStatusJson));

    for (const ServeForward& forward : serveForwards(serveStatusJson, port)) {
        // On the public internet, not an address of the tailnet's.
        if (funneled.contains(forward.host + QLatin1Char(':') + QString::number(forward.port))) {
            continue;
        }

        // The scheme's own port is left out.
        const bool standard = forward.port == (forward.https ? 443 : 80);
        const QString scheme = forward.https ? QStringLiteral("https://") : QStringLiteral("http://");
        const QString host = standard ? forward.host : forward.host + QLatin1Char(':') + QString::number(forward.port);

        if (auto address = pageAddress(scheme + host + forward.path)) {
            return address;
        }
    }

    return std::nullopt;
}

std::optional<QString> funnelSite(QByteArrayView serveStatusJson, int port)
{
    const QStringList funneled = funnelSites(statusObject(serveStatusJson));

    for (const ServeForward& forward : serveForwards(serveStatusJson, port)) {
        QString site = forward.host + QLatin1Char(':') + QString::number(forward.port);

        if (funneled.contains(site)) {
            return site;
        }
    }

    // Already on the tailnet: nothing is run, so nothing is written to 443.
    if (servedAddress(serveStatusJson, port)) {
        return std::nullopt;
    }

    // Where `tailscale serve --bg PORT` writes: https on 443.
    for (const QString& site : funneled) {
        if (site.endsWith(QLatin1String(":443"))) {
            return site;
        }
    }

    return std::nullopt;
}

QString funnelMessage(const QString& site)
{
    return QStringLiteral(
        "Tailscale Funnel is on for %1, which puts what is served there on the public internet, not only on your "
        "tailnet. Matute doesn't put the page there: `tailscale funnel status` shows what is public; turn Funnel "
        "off for that address first."
    ).arg(site);
}

QStringList serveStatusArguments()
{
    return {QStringLiteral("serve"), QStringLiteral("status"), QStringLiteral("--json")};
}

QStringList serveStartArguments(int port)
{
    return {QStringLiteral("serve"), QStringLiteral("--bg"), QString::number(port)};
}

QStringList serveStopArguments(const ServeForward& forward)
{
    QStringList arguments{
        QStringLiteral("serve"),
        (forward.https ? QStringLiteral("--https=") : QStringLiteral("--http=")) + QString::number(forward.port),
    };

    if (forward.path != QLatin1String("/")) {
        arguments.append(QStringLiteral("--set-path=") + forward.path);
    }

    arguments.append(QStringLiteral("off"));
    return arguments;
}

QString tailscaleCommandLine(const QStringList& arguments)
{
    return QStringLiteral("tailscale ") + arguments.join(QLatin1Char(' '));
}

QString tailscaleProgram()
{
    if (qEnvironmentVariableIsSet("MATUTE_TAILSCALE")) {
        return qEnvironmentVariable("MATUTE_TAILSCALE");
    }

    return QStandardPaths::findExecutable(QStringLiteral("tailscale"));
}

QString tailscaleFailure(const QByteArray& output, bool timedOut)
{
    const QString said = QString::fromUtf8(output).trimmed();

    if (timedOut && said.isEmpty()) {
        return QStringLiteral("Tailscale didn't answer.");
    }

    // Waiting is what it does when serving isn't enabled for the tailnet:
    // what it printed says where to enable it.
    if (timedOut) {
        return QStringLiteral("Tailscale is waiting for something:\n\n%1").arg(said);
    }

    return said.isEmpty() ? QStringLiteral("The tailscale command failed without saying why.") : said;
}

QString tailscaleFailure(const TailscaleRun& run)
{
    return tailscaleFailure(run.said, run.timedOut);
}

std::expected<std::optional<QString>, QString> checkBeforeServing(QByteArrayView serveStatusJson, int port)
{
    // Checked first: a page that is already forwarded to may be public.
    if (const auto site = funnelSite(serveStatusJson, port)) {
        return std::unexpected(funnelMessage(*site));
    }

    if (auto address = servedAddress(serveStatusJson, port)) {
        return address;
    }

    if (serveRootTaken(serveStatusJson, port)) {
        return std::unexpected(serveRootTakenMessage(port));
    }

    return std::nullopt;
}

QString noTailscaleMessage()
{
    return QStringLiteral("Tailscale isn't installed on this computer (the `tailscale` command wasn't found).");
}

QString notListedMessage()
{
    return QStringLiteral("Tailscale took the command but doesn't list the page: see `tailscale serve status`.");
}

QString serveRootTakenMessage(int port)
{
    return QStringLiteral(
        "Tailscale already serves something else at this computer's address, and putting the page there would "
        "replace it. `tailscale serve status` shows what; take that down first, or reach 127.0.0.1:%1 some other way."
    ).arg(port);
}

std::optional<QString> tailnetAddress(int port)
{
    const QString tailscale = tailscaleProgram();

    if (tailscale.isEmpty()) {
        return std::nullopt;
    }

    const TailscaleRun status = runTailscale(tailscale, serveStatusArguments(), kServeStatusTimeoutMs);
    return status.ok ? servedAddress(status.output, port) : std::nullopt;
}

std::expected<QString, QString> startServing(int port)
{
    const QString tailscale = tailscaleProgram();

    if (tailscale.isEmpty()) {
        return std::unexpected(noTailscaleMessage());
    }

    const TailscaleRun before = runTailscale(tailscale, serveStatusArguments(), kServeStatusTimeoutMs);

    if (!before.ok) {
        return std::unexpected(tailscaleFailure(before));
    }

    const auto checked = checkBeforeServing(before.output, port);

    if (!checked) {
        return std::unexpected(checked.error());
    }

    if (*checked) {
        return **checked;
    }

    const TailscaleRun started = runTailscale(tailscale, serveStartArguments(port), kServeChangeTimeoutMs);

    if (!started.ok) {
        return std::unexpected(tailscaleFailure(started));
    }

    if (auto address = tailnetAddress(port)) {
        return *address;
    }

    return std::unexpected(notListedMessage());
}

std::expected<int, QString> stopServing(int port)
{
    const QString tailscale = tailscaleProgram();

    if (tailscale.isEmpty()) {
        return 0;
    }

    const TailscaleRun status = runTailscale(tailscale, serveStatusArguments(), kServeStatusTimeoutMs);

    if (!status.ok) {
        return std::unexpected(tailscaleFailure(status));
    }

    int removed = 0;

    for (const ServeForward& forward : serveForwards(status.output, port)) {
        const TailscaleRun stopped = runTailscale(tailscale, serveStopArguments(forward), kServeChangeTimeoutMs);

        if (!stopped.ok) {
            return std::unexpected(tailscaleFailure(stopped));
        }

        ++removed;
    }

    return removed;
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
