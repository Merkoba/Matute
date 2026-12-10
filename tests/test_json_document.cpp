// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/json_document.h"

#include <QJsonDocument>
#include <QTest>

using namespace matute::ctl;

class TestJsonDocument : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void keepsMemberOrder();
    void writesLikeJsonStringify();
    void keepsNumberText();
    void stringEscapes();
    void editsObjects();
    void rejects_data();
    void rejects();
    void reportsLine();
    void depthLimit();
    void agreesWithQt_data();
    void agreesWithQt();
};

void TestJsonDocument::keepsMemberOrder()
{
    const QByteArray input = R"({"z": 1, "a": {"y": true, "b": null}, "m": [3, "x"]})";
    const auto value = json::parse(input);
    QVERIFY(value);
    const json::Object* object = value->object();
    QVERIFY(object);
    QCOMPARE(object->size(), 3U);
    QCOMPARE(object->at(0).key, QStringLiteral("z"));
    QCOMPARE(object->at(1).key, QStringLiteral("a"));
    QCOMPARE(object->at(2).key, QStringLiteral("m"));
    QCOMPARE(object->at(1).value.object()->at(0).key, QStringLiteral("y"));

    // Round trip keeps the order too.
    const auto again = json::parse(json::serialize(*value));
    QVERIFY(again);
    QCOMPARE(*again, *value);
}

void TestJsonDocument::writesLikeJsonStringify()
{
    const auto value = json::parse(R"( {"b":{},"a":[],"c":[1,{"d":"e"}],"f":false} )");
    QVERIFY(value);

    const QByteArray expected = "{\n"
                                "  \"b\": {},\n"
                                "  \"a\": [],\n"
                                "  \"c\": [\n"
                                "    1,\n"
                                "    {\n"
                                "      \"d\": \"e\"\n"
                                "    }\n"
                                "  ],\n"
                                "  \"f\": false\n"
                                "}\n";

    QCOMPARE(json::serialize(*value), expected);

    // A formatted file comes back byte for byte.
    QCOMPARE(json::serialize(*json::parse(expected)), expected);
}

void TestJsonDocument::keepsNumberText()
{
    const auto value = json::parse("[1.50, -0, 1e+10, 12345678901234567890]");
    QVERIFY(value);
    QCOMPARE(json::serialize(*value), QByteArray("[\n  1.50,\n  -0,\n  1e+10,\n  12345678901234567890\n]\n"));
}

void TestJsonDocument::stringEscapes()
{
    const auto value = json::parse(R"(["a\"b\\c\/d\b\f\n\r\t", "\u00e9\u20ac\ud83d\ude00", "é😀", "\ud800x", "\u0001"])");
    QVERIFY(value);
    const json::Array& array = *value->array();
    QCOMPARE(*array.at(0).string(), QStringLiteral("a\"b\\c/d\b\f\n\r\t"));
    QCOMPARE(*array.at(1).string(), QStringLiteral("é€😀"));
    QCOMPARE(*array.at(2).string(), QStringLiteral("é😀"));
    QCOMPARE(*array.at(3).string(), QStringLiteral("\uFFFDx"));

    // Non-ASCII is written raw (as JSON.stringify does), controls escaped.
    QCOMPARE(
        json::serialize(*value),
        QByteArray("[\n  \"a\\\"b\\\\c/d\\b\\f\\n\\r\\t\",\n  \"é€😀\",\n  \"é😀\",\n  \"\uFFFDx\",\n  \"\\u0001\"\n]\n")
    );
}

void TestJsonDocument::editsObjects()
{
    auto value = json::parse(R"({"a": 1, "b": 2, "a": 3})");
    QVERIFY(value);
    json::Object& object = *value->object();

    // Duplicates are kept; find gives the first.
    QCOMPARE(std::get<json::Number>(json::find(object, u"a")->data).text, QStringLiteral("1"));
    QVERIFY(json::find(object, u"zz") == nullptr);

    json::findOrAppend(object, u"c") = json::Value{QStringLiteral("new")};
    QCOMPARE(object.back().key, QStringLiteral("c"));
    json::findOrAppend(object, u"b") = json::Value{true};
    QCOMPARE(object.size(), 4U);

    QVERIFY(json::remove(object, u"a"));
    QVERIFY(!json::remove(object, u"a"));
    QCOMPARE(json::serialize(*value), QByteArray("{\n  \"b\": true,\n  \"c\": \"new\"\n}\n"));
}

void TestJsonDocument::rejects_data()
{
    QTest::addColumn<QByteArray>("input");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("only space") << QByteArray("  \n");
    QTest::newRow("trailing comma") << QByteArray(R"({"a": 1,})");
    QTest::newRow("comment") << QByteArray("{} // x");
    QTest::newRow("two values") << QByteArray("{} {}");
    QTest::newRow("single quotes") << QByteArray("{'a': 1}");
    QTest::newRow("unquoted key") << QByteArray("{a: 1}");
    QTest::newRow("leading zero") << QByteArray("01");
    QTest::newRow("bare dot") << QByteArray("1.");
    QTest::newRow("plus") << QByteArray("+1");
    QTest::newRow("bad exponent") << QByteArray("1e");
    QTest::newRow("raw newline in string") << QByteArray("\"a\nb\"");
    QTest::newRow("bad escape") << QByteArray(R"("\x")");
    QTest::newRow("short unicode") << QByteArray(R"("\u12")");
    QTest::newRow("unterminated") << QByteArray(R"("abc)");
    QTest::newRow("invalid utf8") << QByteArray("\"\xff\xfe\"");
    QTest::newRow("truncated object") << QByteArray(R"({"a": [1, 2)");
    QTest::newRow("tru") << QByteArray("tru");
}

void TestJsonDocument::rejects()
{
    QFETCH(QByteArray, input);
    QVERIFY(!json::parse(input));
}

void TestJsonDocument::reportsLine()
{
    const auto value = json::parse("{\n  \"a\": 1,\n  \"b\": oops\n}");
    QVERIFY(!value);
    QCOMPARE(value.error().line, 3);
}

void TestJsonDocument::depthLimit()
{
    const QByteArray ok = QByteArray(json::kMaxDepth - 1, '[') + QByteArray(json::kMaxDepth - 1, ']');
    QVERIFY(json::parse(ok));
    const QByteArray deep = QByteArray(json::kMaxDepth + 1, '[') + QByteArray(json::kMaxDepth + 1, ']');
    QVERIFY(!json::parse(deep));
}

void TestJsonDocument::agreesWithQt_data()
{
    QTest::addColumn<QByteArray>("input");
    QTest::newRow("settings") << QByteArray(R"j({"model":"opus","permissions":{"allow":["Bash(ls:*)"],"deny":[]},"hooks":{"Stop":[{"hooks":[{"type":"command","command":"say done","timeout":5}]}]}})j");
    QTest::newRow("unicode") << QByteArray(R"({"k":"\u00e9 \ud83d\ude00 \"q\" \\ \/"})");
    QTest::newRow("numbers") << QByteArray(R"([0,-1,2.5,1e3,-1.25E-2])");
}

// Same data as QJsonDocument sees, apart from key order.
void TestJsonDocument::agreesWithQt()
{
    QFETCH(QByteArray, input);
    const auto value = json::parse(input);
    QVERIFY(value);
    QCOMPARE(QJsonDocument::fromJson(json::serialize(*value)), QJsonDocument::fromJson(input));
}

QTEST_GUILESS_MAIN(TestJsonDocument)
#include "test_json_document.moc"
