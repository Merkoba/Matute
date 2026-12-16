// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/qr_code.h"
#include "ctl/web_address.h"

#include <QTest>

using namespace matute::ctl;

// `matutectl web`: the QR code of the page's address and finding the
// address Tailscale serves it at.
class TestQr : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void encodes();
    void renders();
    void servedAddresses();
    void pageAddresses();
};

void TestQr::encodes()
{
    const auto code = encodeQr(QStringLiteral("https://machine.tailnet.ts.net/#token=abcde-fghjk-mnpqr-stuvw"));
    QVERIFY2(code.has_value(), qPrintable(code.error_or(QString())));

    // A QR code is 17 + 4 * version modules wide, versions 1 to 40.
    QVERIFY(code->size >= 21 && code->size <= 177);
    QCOMPARE((code->size - 17) % 4, 0);
    QCOMPARE(code->modules.size(), static_cast<std::size_t>(code->size) * static_cast<std::size_t>(code->size));

    // The finder pattern in each of three corners: a dark 7x7 ring around a
    // light ring around a dark 3x3 center. The fourth corner has none.
    const auto finderAt = [&code](int left, int top) {
        for (int y = 0; y < 7; ++y) {
            for (int x = 0; x < 7; ++x) {
                const bool edge = x == 0 || x == 6 || y == 0 || y == 6;
                const bool center = x >= 2 && x <= 4 && y >= 2 && y <= 4;

                if (code->dark(left + x, top + y) != (edge || center)) {
                    return false;
                }
            }
        }

        return true;
    };

    QVERIFY(finderAt(0, 0));
    QVERIFY(finderAt(code->size - 7, 0));
    QVERIFY(finderAt(0, code->size - 7));
    QVERIFY(!finderAt(code->size - 7, code->size - 7));

    // Outside the square everything is light.
    QVERIFY(!code->dark(-1, 0));
    QVERIFY(!code->dark(0, -1));
    QVERIFY(!code->dark(code->size, 0));
    QVERIFY(!code->dark(0, code->size));

    // The same text gives the same code; another text another one.
    QCOMPARE(encodeQr(QStringLiteral("https://machine.tailnet.ts.net/#token=abcde-fghjk-mnpqr-stuvw"))->modules, code->modules);
    QVERIFY(encodeQr(QStringLiteral("https://machine.tailnet.ts.net/#token=abcde-fghjk-mnpqr-stuvx"))->modules != code->modules);

    // More text than a QR code holds is an error, not a crash.
    const auto tooLong = encodeQr(QString(8000, QLatin1Char('x')));
    QVERIFY(!tooLong.has_value());
    QVERIFY(!tooLong.error().isEmpty());
}

void TestQr::renders()
{
    const auto code = encodeQr(QStringLiteral("hello"));
    QVERIFY(code.has_value());
    const QString text = renderQr(*code);
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);

    // Two rows of modules per line, four light modules around the code.
    QCOMPARE(lines.size(), (code->size + 8 + 1) / 2);

    for (const QString& line : lines) {
        QVERIFY(line.startsWith(QLatin1String("\x1b[38;5;16m\x1b[48;5;231m")));
        QVERIFY(line.endsWith(QLatin1String("\x1b[0m")));
        QString cells = line;
        cells.remove(QLatin1String("\x1b[38;5;16m\x1b[48;5;231m"));
        cells.remove(QLatin1String("\x1b[0m"));
        QCOMPARE(cells.size(), code->size + 8);

        // The quiet zone left and right.
        QVERIFY(cells.startsWith(QLatin1String("    ")));
        QVERIFY(cells.endsWith(QLatin1String("    ")));
    }

    // The quiet zone above; then the top of the finder pattern: the upper
    // row of modules dark, the one under it only at its ends.
    QVERIFY(lines.at(0).contains(QString(code->size + 8, QLatin1Char(' '))));
    QVERIFY(lines.at(1).contains(QString(code->size + 8, QLatin1Char(' '))));
    QVERIFY(lines.at(2).contains(QStringLiteral("    █▀▀▀▀▀█ ")));
}

void TestQr::servedAddresses()
{
    // What `tailscale serve status --json` prints after `tailscale serve --bg 7717`.
    const QByteArray served = R"({
        "TCP": {"443": {"HTTPS": true}},
        "Web": {"nixos.tail1234.ts.net:443": {"Handlers": {"/": {"Proxy": "http://127.0.0.1:7717"}}}}
    })";

    QCOMPARE(servedAddress(served, 7717), std::optional(QStringLiteral("https://nixos.tail1234.ts.net")));
    QCOMPARE(servedAddress(served, 7718), std::nullopt);

    // Another port, a path, and handlers that aren't ours.
    const QByteArray several = R"({"Web": {
        "box.tail1234.ts.net:8443": {"Handlers": {
            "/files": {"Path": "/srv/files"},
            "/other": {"Proxy": "http://127.0.0.1:3000"},
            "/matute": {"Proxy": "http://localhost:7717"}
        }}
    }})";

    QCOMPARE(servedAddress(several, 7717), std::optional(QStringLiteral("https://box.tail1234.ts.net:8443/matute")));
    QCOMPARE(servedAddress(several, 3000), std::optional(QStringLiteral("https://box.tail1234.ts.net:8443/other")));

    // A proxy to another machine isn't this computer's port.
    const QByteArray elsewhere = R"({"Web": {"a.ts.net:443": {"Handlers": {"/": {"Proxy": "http://10.0.0.5:7717"}}}}})";
    QCOMPARE(servedAddress(elsewhere, 7717), std::nullopt);

    // Nothing served, and text that isn't Tailscale's.
    for (const QByteArray& text : {QByteArray("{}"), QByteArray(""), QByteArray("not json"), QByteArray("[]"), QByteArray(R"({"Web": 3})"),
                                   QByteArray(R"({"Web": {"a.ts.net:443": {"Handlers": {"/": {"Proxy": 7717}}}}})"),
                                   QByteArray(R"({"Web": {"a b:443": {"Handlers": {"/": {"Proxy": "http://127.0.0.1:7717"}}}}})")}) {
        QVERIFY2(!servedAddress(text, 7717).has_value(), text.constData());
    }
}

void TestQr::pageAddresses()
{
    QCOMPARE(pageAddress(QStringLiteral("https://box.tail1234.ts.net")), std::optional(QStringLiteral("https://box.tail1234.ts.net")));
    QCOMPARE(pageAddress(QStringLiteral(" https://box.tail1234.ts.net/ ")), std::optional(QStringLiteral("https://box.tail1234.ts.net")));
    QCOMPARE(pageAddress(QStringLiteral("http://192.168.1.5:8080/matute/")), std::optional(QStringLiteral("http://192.168.1.5:8080/matute")));

    // Only a web address, and nothing after it that the token would follow.
    for (const QString& bad : {QStringLiteral(""), QStringLiteral("box.ts.net"), QStringLiteral("ftp://box.ts.net"), QStringLiteral("https://"),
                               QStringLiteral("https://box.ts.net/#token=x"), QStringLiteral("https://box.ts.net/?a=1"),
                               QStringLiteral("https://user:secret@box.ts.net"), QStringLiteral("javascript:alert(1)")}) {
        QVERIFY2(!pageAddress(bad).has_value(), qPrintable(bad));
    }
}

QTEST_GUILESS_MAIN(TestQr)
#include "test_qr.moc"
