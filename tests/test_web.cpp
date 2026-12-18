// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/web_token.h"
#include "config/tab_symbols.h"
#include "protocol/screen.h"
#include "test_client.h"
#include "web/assets.h"
#include "web/http_request.h"
#include "web/web_server.h"
#include "web/web_session.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QWebSocket>

#include <functional>
#include <memory>

using namespace matute;
using namespace matute::web;

// matute-web: the HTTP request parser, the access token, which daemon
// methods a browser may use, and the whole path from a WebSocket through an
// in-process WebServer to a real matuted.
class TestWeb : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void requestHeads();
    void upgradesAndOrigins();
    void tokens();
    void methodFilter();
    void tabIcons();
    void assets();
    void servesFilesAndRefusesTheRest();
    void wrongTokenIsDenied();
    void relaysBetweenBrowserAndDaemon();

private:
    // Sends raw bytes to the server and returns everything it answers
    // before closing the connection.
    [[nodiscard]] QByteArray exchange(const QByteArray& request) const;

    // Opens a WebSocket to the server as a page it served would.
    void open(QWebSocket& socket) const;

    // The next JSON message the socket receives that satisfies predicate.
    QJsonObject waitForMessage(QSignalSpy& messages, const std::function<bool(const QJsonObject&)>& predicate, int timeoutMs = 10000);

    QTemporaryDir m_dir;
    QProcess m_daemon;
    QString m_socketPath;
    std::unique_ptr<WebServer> m_server;
    quint16 m_port = 0;
};

void TestWeb::initTestCase()
{
    QVERIFY(m_dir.isValid());

    // The same echoing "shell" as test_integration.
    const QString shell = m_dir.filePath(QStringLiteral("shell.sh"));
    QFile script(shell);
    QVERIFY(script.open(QIODevice::WriteOnly));

    script.write(
        "#!/bin/sh\n"
        "echo \"ready pane=$MATUTE_PANE_ID\"\n"
        "while IFS= read -r line; do\n"
        "  if [ \"$line\" = exit ]; then exit 0; fi\n"
        "  echo \"got:$line\"\n"
        "done\n"
    );

    script.close();
    QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));

    const QString runtime = m_dir.filePath(QStringLiteral("runtime"));
    QVERIFY(QDir().mkpath(runtime));
    QVERIFY(QFile::setPermissions(runtime, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    m_socketPath = runtime + QStringLiteral("/matuted.sock");

    // The token lives in the state directory, for this process (the
    // server, the token functions) and the daemon alike.
    qputenv("MATUTE_STATE_DIR", m_dir.filePath(QStringLiteral("state")).toLocal8Bit());
    qputenv("MATUTE_RUNTIME_DIR", runtime.toLocal8Bit());

    // The bridge reads config.toml for the tab icons: a test one, with a
    // [tabs.symbols] entry.
    const QString configDir = m_dir.filePath(QStringLiteral("config"));
    QVERIFY(QDir().mkpath(configDir + QStringLiteral("/matute")));
    QFile config(configDir + QStringLiteral("/matute/config.toml"));
    QVERIFY(config.open(QIODevice::WriteOnly));
    config.write("[tabs.symbols]\njabo = \"md-rocket\"\n");
    config.close();
    qputenv("MATUTE_CONFIG_DIR", configDir.toLocal8Bit());
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("MATUTE_SHELL"), shell);
    env.insert(QStringLiteral("MATUTE_SESSION_RESTORE"), QStringLiteral("0"));
    env.remove(QStringLiteral("MATUTE_SOCKET"));
    env.remove(QStringLiteral("MATUTE_PANE_ID"));
    m_daemon.setProcessEnvironment(env);
    m_daemon.setProcessChannelMode(QProcess::ForwardedChannels);
    m_daemon.start(QStringLiteral(MATUTED_PATH), QStringList());
    QVERIFY(m_daemon.waitForStarted());
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(m_socketPath), 10000);

    m_server = std::make_unique<WebServer>(m_socketPath);
    const auto port = m_server->listen(0);
    QVERIFY2(port.has_value(), qPrintable(port.error_or(QString())));
    m_port = *port;
}

void TestWeb::cleanupTestCase()
{
    m_server.reset();

    if (m_daemon.state() != QProcess::NotRunning) {
        m_daemon.terminate();

        if (!m_daemon.waitForFinished(5000)) {
            m_daemon.kill();
            m_daemon.waitForFinished();
        }
    }
}

void TestWeb::requestHeads()
{
    const QByteArray simple = "GET /app.js?v=2 HTTP/1.1\r\nHost: 127.0.0.1:7717\r\nUser-Agent:  curl/8 \r\nX-Empty:\r\n\r\n";
    QCOMPARE(headLength(simple), simple.size());
    QCOMPARE(headLength("GET / HTTP/1.1\r\nHost: x\r\n"), -1);
    QCOMPARE(headLength(simple + "body"), simple.size());

    const auto head = parseRequestHead(simple);
    QVERIFY(head.has_value());
    QCOMPARE(head->method, QByteArray("GET"));
    QCOMPARE(head->path, QByteArray("/app.js"));
    QCOMPARE(head->headers.size(), std::size_t{3});
    QCOMPARE(head->header("host"), QByteArrayView("127.0.0.1:7717"));
    QCOMPARE(head->header("user-agent"), QByteArrayView("curl/8"));
    QCOMPARE(head->header("x-empty"), QByteArrayView(""));
    QVERIFY(head->header("missing").isEmpty());

    // A head with no headers at all is still a request.
    QVERIFY(parseRequestHead("HEAD / HTTP/1.0\r\n\r\n").has_value());

    const QList<QByteArray> malformed = {
        "",
        "GET / HTTP/1.1\r\n",
        "GET / HTTP/1.1\r\nHost: x\r\n",
        "GET /\r\n\r\n",
        "GET / HTTP/2\r\n\r\n",
        "GET  / HTTP/1.1\r\n\r\n",
        "GET relative HTTP/1.1\r\n\r\n",
        "GET /a b HTTP/1.1\r\n\r\n",
        "G(T / HTTP/1.1\r\n\r\n",
        "GET / HTTP/1.1\r\nno colon here\r\n\r\n",
        "GET / HTTP/1.1\r\n: no name\r\n\r\n",
        "GET / HTTP/1.1\r\nBad Name: x\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: x\r\n folded\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: \x01\r\n\r\n",
        "GET /\xc3\xa9 HTTP/1.1\r\n\r\n",
        "GET / HTTP/1.1\nHost: x\n\n",
    };

    for (const QByteArray& request : malformed) {
        QVERIFY2(!parseRequestHead(request).has_value(), request.constData());
    }

    // Bounds: the number of headers and the size of the head.
    QByteArray many = "GET / HTTP/1.1\r\n";

    for (int i = 0; i < kMaxHeaders; ++i) {
        many += "X-N: 1\r\n";
    }

    QVERIFY(parseRequestHead(many + "\r\n").has_value());
    QVERIFY(!parseRequestHead(many + "X-N: 1\r\n\r\n").has_value());
    const QByteArray huge = "GET / HTTP/1.1\r\nX-Big: " + QByteArray(kMaxHeadBytes, 'a') + "\r\n\r\n";
    QVERIFY(!parseRequestHead(huge).has_value());
}

void TestWeb::upgradesAndOrigins()
{
    const auto request = [](const QByteArray& headers) {
        return *parseRequestHead("GET /ws HTTP/1.1\r\n" + headers + "\r\n");
    };

    QVERIFY(isWebSocketUpgrade(request("Upgrade: websocket\r\nConnection: Upgrade\r\n")));
    QVERIFY(isWebSocketUpgrade(request("Upgrade: WebSocket\r\nConnection: keep-alive, upgrade\r\n")));
    QVERIFY(!isWebSocketUpgrade(request("Connection: Upgrade\r\n")));
    QVERIFY(!isWebSocketUpgrade(request("Upgrade: websocket\r\nConnection: keep-alive\r\n")));
    QVERIFY(!isWebSocketUpgrade(request("Upgrade: h2c\r\nConnection: Upgrade\r\n")));
    QVERIFY(!isWebSocketUpgrade(*parseRequestHead("POST /ws HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n")));

    // The page that opens the socket must be one this server served.
    QVERIFY(sameOrigin(request("Host: 127.0.0.1:7717\r\nOrigin: http://127.0.0.1:7717\r\n")));
    QVERIFY(sameOrigin(request("Host: Box.tail.ts.net\r\nOrigin: https://box.tail.ts.net\r\n")));
    QVERIFY(sameOrigin(request("Host: 127.0.0.1:7717\r\nX-Forwarded-Host: box.tail.ts.net\r\nOrigin: https://box.tail.ts.net\r\n")));
    QVERIFY(!sameOrigin(request("Host: 127.0.0.1:7717\r\nOrigin: http://evil.example\r\n")));
    QVERIFY(!sameOrigin(request("Host: 127.0.0.1:7717\r\nOrigin: http://127.0.0.1:7718\r\n")));
    QVERIFY(!sameOrigin(request("Host: 127.0.0.1:7717\r\nOrigin: null\r\n")));
    QVERIFY(!sameOrigin(request("Host: 127.0.0.1:7717\r\n")));
    QVERIFY(!sameOrigin(request("Origin: http://127.0.0.1:7717\r\n")));
    QVERIFY(!sameOrigin(request("Host: 127.0.0.1:7717\r\nX-Forwarded-Host: box\r\nOrigin: https://evil.example\r\n")));
}

void TestWeb::tokens()
{
    QVERIFY(webTokenPath().startsWith(m_dir.path()));
    QFile::remove(webTokenPath());
    QVERIFY(!readWebToken().has_value());

    const auto created = ensureWebToken();
    QVERIFY2(created.has_value(), qPrintable(created.error_or(QString())));
    static const QRegularExpression shape(QStringLiteral("\\A[a-z2-9]{5}(-[a-z2-9]{5}){3}\\z"));
    QVERIFY2(shape.match(*created).hasMatch(), qPrintable(*created));
    QCOMPARE(QFile::permissions(webTokenPath()) & ~(QFileDevice::ReadUser | QFileDevice::WriteUser), QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    // It stays the same until a new one is asked for.
    QCOMPARE(*ensureWebToken(), *created);
    QCOMPARE(*readWebToken(), *created);

    // Typed by hand: letter case, dashes and spaces don't matter.
    QString typed = created->toUpper();
    typed.replace(QLatin1Char('-'), QLatin1Char(' '));
    QVERIFY(webTokenMatches(*created, *created));
    QVERIFY(webTokenMatches(typed, *created));
    QVERIFY(webTokenMatches(QString(*created).remove(QLatin1Char('-')), *created));
    QVERIFY(!webTokenMatches(QString(), *created));
    QVERIFY(!webTokenMatches(created->left(11), *created));
    QVERIFY(!webTokenMatches(*created + QLatin1Char('a'), *created));
    QString wrong = *created;
    wrong[0] = wrong[0] == QLatin1Char('a') ? QLatin1Char('b') : QLatin1Char('a');
    QVERIFY(!webTokenMatches(wrong, *created));

    // Nothing matches a token that isn't one (an emptied or damaged file).
    QVERIFY(!webTokenMatches(QString(), QString()));
    QVERIFY(!webTokenMatches(QStringLiteral("short"), QStringLiteral("short")));

    const auto renewed = createWebToken();
    QVERIFY(renewed.has_value());
    QVERIFY(*renewed != *created);
    QVERIFY(!webTokenMatches(*created, *renewed));

    QFile damaged(webTokenPath());
    QVERIFY(damaged.open(QIODevice::WriteOnly | QIODevice::Truncate));
    damaged.write("not a token\n");
    damaged.close();
    QVERIFY(!readWebToken().has_value());

    // ...and ensure replaces it with a good one.
    const auto repaired = ensureWebToken();
    QVERIFY(repaired.has_value());
    QVERIFY(shape.match(*repaired).hasMatch());
}

void TestWeb::methodFilter()
{
    // What the page uses.
    QVERIFY(requestAllowed(u"session.watch"));
    QVERIFY(requestAllowed(u"pane.read_rows"));
    QVERIFY(notificationAllowed(u"pane.input.key", {}));
    QVERIFY(notificationAllowed(u"pane.input.text", {}));
    QVERIFY(notificationAllowed(u"pane.input.paste", {}));

    // Of the mouse, the wheel only.
    protocol::MouseInput mouse;
    mouse.pane = 1;
    mouse.cells = true;

    for (const auto button : {protocol::MouseButton::WheelUp, protocol::MouseButton::WheelDown, protocol::MouseButton::WheelLeft, protocol::MouseButton::WheelRight}) {
        mouse.button = button;
        QVERIFY(notificationAllowed(u"pane.input.mouse", mouse.toJson()));
    }

    for (const auto button : {protocol::MouseButton::Left, protocol::MouseButton::Middle, protocol::MouseButton::Right, protocol::MouseButton::None}) {
        mouse.button = button;
        QVERIFY(!notificationAllowed(u"pane.input.mouse", mouse.toJson()));
    }

    mouse.button = protocol::MouseButton::WheelUp;
    mouse.action = protocol::MouseAction::Motion;
    QVERIFY(!notificationAllowed(u"pane.input.mouse", mouse.toJson()));
    mouse.action = protocol::MouseAction::Release;
    QVERIFY(!notificationAllowed(u"pane.input.mouse", mouse.toJson()));
    QVERIFY(!notificationAllowed(u"pane.input.mouse", {}));

    // Everything that changes the session, its settings or the daemon stays out.
    for (const QStringView name : {u"daemon.shutdown", u"session.attach", u"session.configure", u"hello", u"tab.create", u"tab.close",
                                   u"pane.close", u"pane.split", u"pane.resize", u"pane.send_text", u"agent.notify", u"pane.input.key", u""}) {
        QVERIFY2(!requestAllowed(name), qPrintable(name.toString()));
    }

    for (const QStringView name : {u"pane.input.focus", u"session.watch", u"daemon.shutdown", u""}) {
        QVERIFY2(!notificationAllowed(name, {}), qPrintable(name.toString()));
    }
}

void TestWeb::tabIcons()
{
    matute::config::Settings settings;
    settings.tabIcons = false;
    settings.tabSymbols[QStringLiteral("real enough records")] = QStringLiteral("R");
    settings.tabColors[QStringLiteral("jabo")] = QStringLiteral("pink");
    const QJsonObject icons = matute::web::tabIconsJson(settings, QStringLiteral("/home/me/"));
    QVERIFY(!icons.value(QLatin1String("enabled")).toBool());
    QCOMPARE(icons.value(QLatin1String("home")).toString(), QStringLiteral("/home/me"));
    QCOMPARE(icons.value(QLatin1String("mine")).toObject().value(QLatin1String("real enough records")).toString(), QStringLiteral("R"));
    QCOMPARE(icons.value(QLatin1String("colors")).toObject().value(QLatin1String("jabo")).toString(), QStringLiteral("pink"));
    QVERIFY(!icons.value(QLatin1String("home_symbol")).toString().isEmpty());
    QVERIFY(!icons.value(QLatin1String("no_letter_symbol")).toString().isEmpty());

    // Every built-in word, each one glyph.
    const QJsonObject words = icons.value(QLatin1String("words")).toObject();
    QCOMPARE(static_cast<std::size_t>(words.size()), matute::config::builtinTabSymbolWords().size());
    QCOMPARE(words.value(QLatin1String("ssh")).toString().toUcs4().size(), 1);
}

void TestWeb::assets()
{
    const auto page = findAsset("/");
    QVERIFY(page.has_value());
    QVERIFY(page->body.contains("<title>Matute</title>"));
    QVERIFY(page->contentType.startsWith("text/html"));
    QVERIFY(!page->cacheable);

    for (const QByteArrayView path : {QByteArrayView("/app.js"), QByteArrayView("/app.css"), QByteArrayView("/icon.svg")}) {
        const auto asset = findAsset(path);
        QVERIFY2(asset.has_value() && !asset->body.isEmpty(), path.constData());
    }

    // Every font the stylesheet names is there.
    const QByteArray css = findAsset("/app.css")->body;
    static const QRegularExpression fontUrl(QStringLiteral("url\\(\"(/fonts/[^\"]+)\"\\)"));
    auto fonts = fontUrl.globalMatch(QString::fromUtf8(css));
    int count = 0;

    while (fonts.hasNext()) {
        const QByteArray path = fonts.next().captured(1).toUtf8();
        const auto font = findAsset(path);
        QVERIFY2(font.has_value() && font->cacheable && font->body.size() > 10000, path.constData());
        ++count;
    }

    QCOMPARE(count, 8);

    // Only the listed paths exist: nothing is ever looked up by name.
    for (const QByteArrayView path : {QByteArrayView("/index.html"), QByteArrayView("/app.js/"), QByteArrayView("/../web/app.js"),
                                      QByteArrayView("/fonts/"), QByteArrayView("/fonts/../app.js"), QByteArrayView("//"), QByteArrayView("")}) {
        QVERIFY2(!findAsset(path).has_value(), path.constData());
    }
}

QByteArray TestWeb::exchange(const QByteArray& request) const
{
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, m_port);
    QByteArray answer;

    // The server is in this thread: everything happens in the event loop.
    if (!QTest::qWaitFor([&socket] { return socket.state() == QAbstractSocket::ConnectedState; }, 5000)) {
        return answer;
    }

    socket.write(request);

    // Whatever arrived by the deadline is the answer; the callers check it.
    const bool closed = QTest::qWaitFor([&socket, &answer] {
        answer += socket.readAll();
        return socket.state() == QAbstractSocket::UnconnectedState;
    }, 5000);

    if (!closed) {
        qWarning() << "the server kept the connection open";
    }

    answer += socket.readAll();
    return answer;
}

void TestWeb::servesFilesAndRefusesTheRest()
{
    const QByteArray page = exchange("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QVERIFY2(page.startsWith("HTTP/1.1 200 OK\r\n"), page.left(200).constData());
    QVERIFY(page.contains("Content-Security-Policy: default-src 'none'"));
    QVERIFY(page.contains("X-Content-Type-Options: nosniff"));
    QVERIFY(page.contains("Cache-Control: no-cache"));
    QVERIFY(page.contains("<title>Matute</title>"));

    // HEAD: the same headers, no body.
    const QByteArray head = exchange("HEAD /app.js HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QVERIFY(head.startsWith("HTTP/1.1 200 OK\r\n"));
    QVERIFY(head.endsWith("\r\n\r\n"));

    QVERIFY(exchange("GET /fonts/mono-regular.ttf HTTP/1.1\r\nHost: x\r\n\r\n").contains("Cache-Control: private, max-age="));
    QVERIFY(exchange("GET /nope HTTP/1.1\r\nHost: x\r\n\r\n").startsWith("HTTP/1.1 404 "));
    QVERIFY(exchange("GET /../../etc/passwd HTTP/1.1\r\nHost: x\r\n\r\n").startsWith("HTTP/1.1 404 "));
    QVERIFY(exchange("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\n\r\n").startsWith("HTTP/1.1 405 "));
    QVERIFY(exchange("garbage\r\n\r\n").startsWith("HTTP/1.1 400 "));
    QVERIFY(exchange("GET / HTTP/1.1\r\nX: " + QByteArray(kMaxHeadBytes, 'a')).startsWith("HTTP/1.1 431 "));

    // A body is never read, nor kept: the answer comes all the same.
    QVERIFY(exchange("POST / HTTP/1.1\r\nHost: x\r\n\r\n" + QByteArray(qsizetype{1024} * 1024, 'a')).startsWith("HTTP/1.1 405 "));

    // A WebSocket only for /ws, and only from a page of this server.
    const QByteArray upgrade = "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n";
    const QByteArray host = "Host: 127.0.0.1:" + QByteArray::number(m_port) + "\r\n";
    QVERIFY(exchange("GET /ws HTTP/1.1\r\n" + host + upgrade + "Origin: http://evil.example\r\n\r\n").startsWith("HTTP/1.1 403 "));
    QVERIFY(exchange("GET /ws HTTP/1.1\r\n" + host + upgrade + "\r\n").startsWith("HTTP/1.1 403 "));
    QVERIFY(exchange("GET / HTTP/1.1\r\n" + host + upgrade + "Origin: http://127.0.0.1:" + QByteArray::number(m_port) + "\r\n\r\n").startsWith("HTTP/1.1 403 "));
}

void TestWeb::open(QWebSocket& socket) const
{
    socket.open(QUrl(QStringLiteral("ws://127.0.0.1:%1/ws").arg(m_port)));
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::ConnectedState, 5000);
}

QJsonObject TestWeb::waitForMessage(QSignalSpy& messages, const std::function<bool(const QJsonObject&)>& predicate, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();

    for (;;) {
        while (!messages.isEmpty()) {
            const QJsonObject message = QJsonDocument::fromJson(messages.takeFirst().at(0).toString().toUtf8()).object();

            if (predicate(message)) {
                return message;
            }
        }

        if (clock.elapsed() >= timeoutMs) {
            return {};
        }

        messages.wait(static_cast<int>(timeoutMs - clock.elapsed()));
    }
}

void TestWeb::wrongTokenIsDenied()
{
    QVERIFY(ensureWebToken().has_value());
    QWebSocket socket(QStringLiteral("http://127.0.0.1:%1").arg(m_port));
    QSignalSpy messages(&socket, &QWebSocket::textMessageReceived);
    QSignalSpy closed(&socket, &QWebSocket::disconnected);
    open(socket);
    QElapsedTimer clock;
    clock.start();
    socket.sendTextMessage(QStringLiteral(R"({"jsonrpc":"2.0","method":"web.auth","params":{"token":"aaaaa-aaaaa-aaaaa-aaaaa"}})"));

    const QJsonObject denied = waitForMessage(messages, [](const QJsonObject& message) {
        return message.value(QLatin1String("method")).toString() == QLatin1String("web.denied");
    });

    QCOMPARE(denied.value(QLatin1String("params")).toObject().value(QLatin1String("reason")).toString(), QStringLiteral("token"));

    // Answered late, to slow guessing down, and then the door is shut.
    QVERIFY(clock.elapsed() >= WebSession::kDenyDelayMs - 100);
    QTRY_VERIFY_WITH_TIMEOUT(!closed.isEmpty(), 5000);

    // Anything that isn't the token message is a wrong token too.
    QWebSocket rude(QStringLiteral("http://127.0.0.1:%1").arg(m_port));
    QSignalSpy rudeMessages(&rude, &QWebSocket::textMessageReceived);
    open(rude);
    rude.sendTextMessage(QStringLiteral(R"({"jsonrpc":"2.0","id":1,"method":"daemon.shutdown","params":{}})"));

    const QJsonObject refused = waitForMessage(rudeMessages, [](const QJsonObject& message) {
        return message.contains(QLatin1String("method"));
    });

    QCOMPARE(refused.value(QLatin1String("method")).toString(), QStringLiteral("web.denied"));
}

void TestWeb::relaysBetweenBrowserAndDaemon()
{
    // A tab for the page to show.
    TestClient ctl;
    QVERIFY(ctl.connect(m_socketPath, QStringLiteral("ctl")));
    const auto tab = ctl.call(QStringLiteral("tab.create"), {});
    QVERIFY(tab.has_value());
    const int pane = tab->toObject().value(QLatin1String("pane")).toInt();
    QVERIFY(pane > 0);

    const auto token = ensureWebToken();
    QVERIFY(token.has_value());
    QWebSocket socket(QStringLiteral("http://127.0.0.1:%1").arg(m_port));
    QSignalSpy messages(&socket, &QWebSocket::textMessageReceived);
    open(socket);

    const auto send = [&socket](const QJsonObject& message) {
        socket.sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
    };

    const auto request = [&send](int id, const QString& name, const QJsonObject& params) {
        send({{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), id}, {QStringLiteral("method"), name}, {QStringLiteral("params"), params}});
    };

    const auto notify = [&send](const QString& name, const QJsonObject& params) {
        send({{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("method"), name}, {QStringLiteral("params"), params}});
    };

    const auto isMethod = [](const QString& name) {
        return [name](const QJsonObject& message) {
            return message.value(QLatin1String("method")).toString() == name;
        };
    };

    const auto isReply = [](int id) {
        return [id](const QJsonObject& message) {
            return !message.contains(QLatin1String("method")) && message.value(QLatin1String("id")).toInt() == id;
        };
    };

    // The token opens the session: the page gets the layout and the panes.
    notify(QStringLiteral("web.auth"), {{QStringLiteral("token"), token->toUpper()}});
    const QJsonObject ready = waitForMessage(messages, isMethod(QStringLiteral("web.ready"))).value(QLatin1String("params")).toObject();
    QCOMPARE(ready.value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray().size(), 1);
    QCOMPARE(ready.value(QLatin1String("panes")).toArray().size(), 1);
    QVERIFY(!ready.value(QLatin1String("version")).toString().isEmpty());

    // And what it needs for the tab icons, the file's [tabs.symbols] included.
    const QJsonObject icons = ready.value(QLatin1String("icons")).toObject();
    QVERIFY(icons.value(QLatin1String("enabled")).toBool());
    QCOMPARE(icons.value(QLatin1String("mine")).toObject().value(QLatin1String("jabo")).toString(), QStringLiteral("\U000F0463"));

    // Watching the pane brings its screen.
    request(1, QStringLiteral("session.watch"), {{QStringLiteral("panes"), QJsonArray{pane}}});
    QVERIFY(waitForMessage(messages, isReply(1)).contains(QLatin1String("result")));

    const QJsonObject screen = waitForMessage(messages, isMethod(QStringLiteral("screen.update")));
    QCOMPARE(screen.value(QLatin1String("params")).toObject().value(QLatin1String("pane")).toInt(), pane);
    QVERIFY(screen.value(QLatin1String("params")).toObject().value(QLatin1String("full")).toBool());

    // Typing reaches the shell, and its answer comes back as an update.
    notify(QStringLiteral("pane.input.text"), {{QStringLiteral("pane"), pane}, {QStringLiteral("text"), QStringLiteral("from-the-web")}});
    protocol::KeyInput enter;
    enter.pane = static_cast<protocol::PaneId>(pane);
    enter.code = QStringLiteral("Enter");
    notify(QStringLiteral("pane.input.key"), enter.toJson());

    const QJsonObject echoed = waitForMessage(messages, [](const QJsonObject& message) {
        return QJsonDocument(message).toJson().contains("got:from-the-web");
    });

    QVERIFY(!echoed.isEmpty());

    // The page's own "are you there" is answered by the bridge.
    request(7, QStringLiteral("web.ping"), {});
    QVERIFY(waitForMessage(messages, isReply(7)).contains(QLatin1String("result")));

    // History pages are allowed.
    request(2, QStringLiteral("pane.read_rows"), {{QStringLiteral("pane"), pane}, {QStringLiteral("from"), 0}, {QStringLiteral("count"), 50}});
    const QJsonObject rows = waitForMessage(messages, isReply(2));
    QVERIFY(QJsonDocument(rows).toJson().contains("got:from-the-web"));

    // What the page has no business doing is answered by the bridge and
    // never reaches the daemon, which carries on.
    request(3, QStringLiteral("daemon.shutdown"), {});
    QCOMPARE(waitForMessage(messages, isReply(3)).value(QLatin1String("error")).toObject().value(QLatin1String("code")).toInt(), -32601);
    request(4, QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab->toObject().value(QLatin1String("tab")).toInt()}});
    QCOMPARE(waitForMessage(messages, isReply(4)).value(QLatin1String("error")).toObject().value(QLatin1String("code")).toInt(), -32601);
    protocol::MouseInput click;
    click.pane = static_cast<protocol::PaneId>(pane);
    click.button = protocol::MouseButton::Left;
    notify(QStringLiteral("pane.input.mouse"), click.toJson());
    socket.sendTextMessage(QStringLiteral("not json"));
    request(5, QStringLiteral("session.watch"), {{QStringLiteral("panes"), QJsonArray{pane}}});
    QVERIFY(waitForMessage(messages, isReply(5)).contains(QLatin1String("result")));
    QCOMPARE(ctl.call(QStringLiteral("session.list"), {})->toObject().value(QLatin1String("panes")).toArray().size(), 1);

    // A new token locks out the next browser at once (the one that is in
    // is dropped at its next keepalive, half a minute at most).
    QVERIFY(createWebToken().has_value());
    QWebSocket late(QStringLiteral("http://127.0.0.1:%1").arg(m_port));
    QSignalSpy lateMessages(&late, &QWebSocket::textMessageReceived);
    open(late);
    late.sendTextMessage(QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("method"), QStringLiteral("web.auth")}, {QStringLiteral("params"), QJsonObject{{QStringLiteral("token"), *token}}}}).toJson()));
    QCOMPARE(waitForMessage(lateMessages, isMethod(QStringLiteral("web.denied"))).value(QLatin1String("params")).toObject().value(QLatin1String("reason")).toString(), QStringLiteral("token"));
    request(6, QStringLiteral("session.watch"), {{QStringLiteral("panes"), QJsonArray()}});
    QVERIFY(waitForMessage(messages, isReply(6)).contains(QLatin1String("result")));

    // The daemon going away closes the browser's socket.
    QSignalSpy closed(&socket, &QWebSocket::disconnected);
    QVERIFY(ctl.call(QStringLiteral("daemon.shutdown"), {}).has_value());
    QTRY_VERIFY_WITH_TIMEOUT(!closed.isEmpty(), 10000);

    // Not waitForFinished: the loop above may already have seen the daemon
    // exit, and waiting on a finished process reports failure.
    QTRY_COMPARE_WITH_TIMEOUT(m_daemon.state(), QProcess::NotRunning, 10000);
}

QTEST_GUILESS_MAIN(TestWeb)
#include "test_web.moc"
