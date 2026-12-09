// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/frame.h"

#include <QTest>

using namespace matute::protocol;

class TestFrame : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void roundTrip();
    void byteByByte();
    void severalFramesInOneChunk();
    void zeroLengthIsError();
    void oversizedIsError();
    void unknownKindIsError();
    void errorIsSticky();
    void maximumSizeAccepted();
};

// Builds a raw header for a given length field and kind.
static QByteArray header(quint32 length, char kind)
{
    QByteArray out;
    out.append(static_cast<char>((length >> 24U) & 0xFFU));
    out.append(static_cast<char>((length >> 16U) & 0xFFU));
    out.append(static_cast<char>((length >> 8U) & 0xFFU));
    out.append(static_cast<char>(length & 0xFFU));
    out.append(kind);
    return out;
}

void TestFrame::roundTrip()
{
    auto frame = encodeFrame(FrameKind::Json, "{\"a\":1}");
    QVERIFY(frame.has_value());
    QCOMPARE(frame->size(), 4 + 1 + 7);

    FrameDecoder decoder;
    decoder.feed(*frame);
    auto decoded = decoder.next();
    QVERIFY(decoded.has_value());
    QVERIFY(decoded->has_value());
    QCOMPARE((*decoded)->kind, FrameKind::Json);
    QCOMPARE((*decoded)->payload, QByteArray("{\"a\":1}"));

    auto empty = decoder.next();
    QVERIFY(empty.has_value());
    QVERIFY(!empty->has_value());
    QCOMPARE(decoder.bufferedBytes(), 0);
}

void TestFrame::byteByByte()
{
    const QByteArray frame = *encodeFrame(FrameKind::Binary, QByteArray(1000, 'x'));
    FrameDecoder decoder;

    for (qsizetype i = 0; i < frame.size() - 1; ++i) {
        decoder.feed(frame.mid(i, 1));
        auto next = decoder.next();
        QVERIFY(next.has_value());
        QVERIFY(!next->has_value());
    }

    decoder.feed(frame.right(1));
    auto next = decoder.next();
    QVERIFY(next.has_value() && next->has_value());
    QCOMPARE((*next)->kind, FrameKind::Binary);
    QCOMPARE((*next)->payload.size(), 1000);
}

void TestFrame::severalFramesInOneChunk()
{
    QByteArray stream;

    for (int i = 0; i < 50; ++i) {
        stream += *encodeFrame(FrameKind::Json, QByteArray::number(i));
    }

    FrameDecoder decoder;
    decoder.feed(stream);

    for (int i = 0; i < 50; ++i) {
        auto next = decoder.next();
        QVERIFY(next.has_value() && next->has_value());
        QCOMPARE((*next)->payload, QByteArray::number(i));
    }

    QVERIFY(!decoder.next()->has_value());
}

void TestFrame::zeroLengthIsError()
{
    FrameDecoder decoder;
    decoder.feed(QByteArray(4, '\0'));
    auto next = decoder.next();
    QVERIFY(!next.has_value());
    QCOMPARE(next.error(), FrameError::Empty);
}

void TestFrame::oversizedIsError()
{
    FrameDecoder decoder;

    // The length is rejected from the header alone, before any payload arrives.
    decoder.feed(header(static_cast<quint32>(kMaxFrameSize + 1), 0x01));
    auto next = decoder.next();
    QVERIFY(!next.has_value());
    QCOMPARE(next.error(), FrameError::TooLarge);

    QVERIFY(!encodeFrame(FrameKind::Json, QByteArray(static_cast<qsizetype>(kMaxFrameSize), 'x')).has_value());
}

void TestFrame::unknownKindIsError()
{
    FrameDecoder decoder;
    decoder.feed(header(2, 0x07) + "x");
    auto next = decoder.next();
    QVERIFY(!next.has_value());
    QCOMPARE(next.error(), FrameError::UnknownKind);
}

void TestFrame::errorIsSticky()
{
    FrameDecoder decoder;
    decoder.feed(QByteArray(4, '\0'));
    QVERIFY(!decoder.next().has_value());
    decoder.feed(*encodeFrame(FrameKind::Json, "{}"));
    QVERIFY(!decoder.next().has_value());
}

void TestFrame::maximumSizeAccepted()
{
    const QByteArray payload(static_cast<qsizetype>(kMaxFrameSize - 1), 'y');
    auto frame = encodeFrame(FrameKind::Binary, payload);
    QVERIFY(frame.has_value());

    FrameDecoder decoder;
    decoder.feed(*frame);
    auto next = decoder.next();
    QVERIFY(next.has_value() && next->has_value());
    QCOMPARE((*next)->payload.size(), payload.size());
}

QTEST_GUILESS_MAIN(TestFrame)
#include "test_frame.moc"
