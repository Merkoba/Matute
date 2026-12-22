// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/params.h"
#include "protocol/rpc.h"

#include <QJsonArray>
#include <QTest>

using namespace matute::protocol;

class TestRpc : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void parsesRequest();
    void parsesNotification();
    void parsesResult();
    void parsesError();
    void roundTripsEncoders();
    void rejectsMalformed_data();
    void rejectsMalformed();
    void intParams();
    void idParams();
    void stringParams();
    void boolParams();
};

void TestRpc::parsesRequest()
{
    auto message = parseMessage(R"({"jsonrpc":"2.0","id":7,"method":"pane.split","params":{"pane":3}})");
    QVERIFY(message.has_value());
    const auto* request = std::get_if<Request>(&*message);
    QVERIFY(request != nullptr);
    QCOMPARE(request->id, 7);
    QCOMPARE(request->method, QStringLiteral("pane.split"));
    QCOMPARE(request->params.value(QLatin1String("pane")).toInt(), 3);
}

void TestRpc::parsesNotification()
{
    auto message = parseMessage(R"({"jsonrpc":"2.0","method":"pane.bell"})");
    QVERIFY(message.has_value());
    const auto* notification = std::get_if<Notification>(&*message);
    QVERIFY(notification != nullptr);
    QCOMPARE(notification->method, QStringLiteral("pane.bell"));
    QVERIFY(notification->params.isEmpty());
}

void TestRpc::parsesResult()
{
    auto message = parseMessage(R"({"jsonrpc":"2.0","id":1,"result":{"ok":true}})");
    QVERIFY(message.has_value());
    const auto* response = std::get_if<Response>(&*message);
    QVERIFY(response != nullptr);
    QVERIFY(response->outcome.has_value());
    QCOMPARE(response->outcome->toObject().value(QLatin1String("ok")).toBool(), true);
}

void TestRpc::parsesError()
{
    auto message = parseMessage(R"({"jsonrpc":"2.0","id":1,"error":{"code":-32001,"message":"nope","data":{"x":1}}})");
    QVERIFY(message.has_value());
    const auto* response = std::get_if<Response>(&*message);
    QVERIFY(response != nullptr);
    QVERIFY(!response->outcome.has_value());
    QCOMPARE(response->outcome.error().code, -32001);
    QCOMPARE(response->outcome.error().message, QStringLiteral("nope"));
}

void TestRpc::roundTripsEncoders()
{
    auto request = parseMessage(encodeRequest(42, QStringLiteral("hello"), QJsonObject{{QStringLiteral("a"), 1}}));
    QVERIFY(request.has_value() && std::holds_alternative<Request>(*request));

    auto notification = parseMessage(encodeNotification(QStringLiteral("x.y"), {}));
    QVERIFY(notification.has_value() && std::holds_alternative<Notification>(*notification));

    auto result = parseMessage(encodeResult(9, QJsonValue(5)));
    QVERIFY(result.has_value() && std::get<Response>(*result).outcome.has_value());

    auto error = parseMessage(encodeError(9, RpcError::make(ErrorCode::NoSuchPane, QStringLiteral("gone"))));
    QVERIFY(error.has_value());
    QCOMPARE(std::get<Response>(*error).outcome.error().code, static_cast<int>(ErrorCode::NoSuchPane));
}

void TestRpc::rejectsMalformed_data()
{
    QTest::addColumn<QByteArray>("json");
    QTest::newRow("not json") << QByteArray("{nope");
    QTest::newRow("array") << QByteArray("[1,2]");
    QTest::newRow("no version") << QByteArray(R"({"id":1,"method":"x"})");
    QTest::newRow("wrong version") << QByteArray(R"({"jsonrpc":"1.0","id":1,"method":"x"})");
    QTest::newRow("method not string") << QByteArray(R"({"jsonrpc":"2.0","id":1,"method":5})");
    QTest::newRow("empty method") << QByteArray(R"({"jsonrpc":"2.0","id":1,"method":""})");
    QTest::newRow("params not object") << QByteArray(R"({"jsonrpc":"2.0","id":1,"method":"x","params":[1]})");
    QTest::newRow("fractional id") << QByteArray(R"({"jsonrpc":"2.0","id":1.5,"method":"x"})");
    QTest::newRow("huge id") << QByteArray(R"({"jsonrpc":"2.0","id":1e300,"method":"x"})");
    QTest::newRow("string id") << QByteArray(R"({"jsonrpc":"2.0","id":"1","method":"x"})");
    QTest::newRow("response without result") << QByteArray(R"({"jsonrpc":"2.0","id":1})");
    QTest::newRow("error without code") << QByteArray(R"({"jsonrpc":"2.0","id":1,"error":{"message":"x"}})");
}

void TestRpc::rejectsMalformed()
{
    QFETCH(QByteArray, json);
    QVERIFY(!parseMessage(json).has_value());
}

void TestRpc::intParams()
{
    const QJsonObject params{
        {QStringLiteral("a"), 5},
        {QStringLiteral("b"), 2.5},
        {QStringLiteral("c"), QStringLiteral("5")},
        {QStringLiteral("d"), 1e300},
    };

    QCOMPARE(*requireInt(params, QLatin1StringView("a"), 0, 10), 5);
    QVERIFY(!requireInt(params, QLatin1StringView("a"), 6, 10).has_value());
    QVERIFY(!requireInt(params, QLatin1StringView("b"), 0, 10).has_value());
    QVERIFY(!requireInt(params, QLatin1StringView("c"), 0, 10).has_value());
    QVERIFY(!requireInt(params, QLatin1StringView("d"), 0, 10).has_value());
    QVERIFY(!requireInt(params, QLatin1StringView("missing"), 0, 10).has_value());
    QVERIFY(!optionalInt(params, QLatin1StringView("missing"), 0, 10)->has_value());
}

void TestRpc::idParams()
{
    const QJsonObject params{
        {QStringLiteral("zero"), 0},
        {QStringLiteral("negative"), -3},
        {QStringLiteral("ok"), 12},
    };

    QVERIFY(!requireId(params, QLatin1StringView("zero")).has_value());
    QVERIFY(!requireId(params, QLatin1StringView("negative")).has_value());
    QCOMPARE(*requireId(params, QLatin1StringView("ok")), 12U);
}

void TestRpc::stringParams()
{
    const QJsonObject params{
        {QStringLiteral("s"), QStringLiteral("hello")},
        {QStringLiteral("n"), 1},
    };

    QCOMPARE(*requireString(params, QLatin1StringView("s"), 10), QStringLiteral("hello"));
    QVERIFY(!requireString(params, QLatin1StringView("s"), 3).has_value());
    QVERIFY(!requireString(params, QLatin1StringView("n"), 10).has_value());
    QVERIFY(!optionalString(params, QLatin1StringView("missing"), 10)->has_value());
}

void TestRpc::boolParams()
{
    const QJsonObject params{
        {QStringLiteral("t"), true},
        {QStringLiteral("n"), 1},
    };

    QCOMPARE(*optionalBool(params, QLatin1StringView("t"), false), true);
    QCOMPARE(*optionalBool(params, QLatin1StringView("missing"), true), true);
    QVERIFY(!optionalBool(params, QLatin1StringView("n"), false).has_value());

    // Without a fallback, a missing key stays unset.
    QCOMPARE(optionalBool(params, QLatin1StringView("t"))->value_or(false), true);
    QVERIFY(!optionalBool(params, QLatin1StringView("missing"))->has_value());
    QVERIFY(!optionalBool(params, QLatin1StringView("n")).has_value());
}

QTEST_GUILESS_MAIN(TestRpc)
#include "test_rpc.moc"
