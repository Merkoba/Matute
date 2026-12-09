// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Screen update costs (docs/protocol.md §5.3): building, encoding and decoding
// a full 300x80 screen of mixed styles, scrollback pages through grid refs,
// and a simulated `cat` of 100 MB with one frame per read budget. Not part of
// ctest; run with ./run.sh --bench (Release build, no sanitizers).

#include "daemon/vt_terminal.h"
#include "protocol/frame.h"
#include "protocol/rpc.h"
#include "protocol/screen.h"

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QTest>

#include <random>

using namespace matute;

namespace {

constexpr std::uint16_t kCols = 300;
constexpr std::uint16_t kRows = 80;

// Lines of mixed output: short runs with 256-color and truecolor
// foregrounds, some backgrounds, bold/italic/underline, a few wide characters.
QByteArray mixedOutput(int lines, std::uint32_t seed)
{
    std::minstd_rand random(seed);
    QByteArray out;

    for (int line = 0; line < lines; ++line) {
        int column = 0;

        while (column < kCols - 2) {
            const auto pick = random() % 10;

            if (pick < 4) {
                out += "\x1b[38;5;" + QByteArray::number(static_cast<int>(random() % 256)) + "m";
            } else if (pick < 6) {
                out += "\x1b[38;2;" + QByteArray::number(static_cast<int>(random() % 256)) + ";80;200m";
            } else if (pick < 7) {
                out += "\x1b[1;4;48;5;" + QByteArray::number(static_cast<int>(random() % 256)) + "m";
            } else {
                out += "\x1b[0m";
            }

            const int length = 1 + static_cast<int>(random() % 12);

            for (int i = 0; i < length && column < kCols - 2; ++i) {
                if (random() % 40 == 0) {
                    out += "\xe6\x97\xa5";
                    column += 2;
                } else {
                    out += static_cast<char>('a' + random() % 26);
                    ++column;
                }
            }
        }

        out += "\x1b[0m\r\n";
    }

    return out;
}

std::unique_ptr<daemon::VtTerminal> filledTerminal(int lines)
{
    auto vt = daemon::VtTerminal::create(kCols, kRows, {});

    if (!vt) {
        return nullptr;
    }

    (*vt)->write(mixedOutput(lines, 42));
    return std::move(*vt);
}

protocol::ScreenUpdate fullUpdate(daemon::VtTerminal& vt)
{
    daemon::ScreenDamage damage;
    protocol::ScreenUpdate update;
    vt.collectDamage(damage);
    damage.full = true;
    vt.buildUpdate(damage, update);
    update.pane = 1;
    return update;
}

// Notification frame for an update, as the daemon sends it.
QByteArray frameOf(const protocol::ScreenUpdate& update)
{
    return *protocol::encodeFrame(protocol::FrameKind::Json, protocol::encodeNotification(protocol::method::kScreenUpdate, update.toJson()));
}

} // namespace

class BenchScreen : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void buildFullScreen();
    void encodeFullScreen();
    void decodeFullScreen();
    void encodeFullScreenBinary();
    void decodeFullScreenBinary();
    void readRowsOldest();
    void readRowsNewest();
    void catHundredMegabytes();
    void plainTextFrame();
};

void BenchScreen::buildFullScreen()
{
    auto vt = filledTerminal(kRows);
    QVERIFY(vt != nullptr);

    QBENCHMARK {
        fullUpdate(*vt);
    }
}

void BenchScreen::encodeFullScreen()
{
    auto vt = filledTerminal(kRows);
    QVERIFY(vt != nullptr);
    const protocol::ScreenUpdate update = fullUpdate(*vt);

    QBENCHMARK {
        frameOf(update);
    }
}

void BenchScreen::decodeFullScreen()
{
    auto vt = filledTerminal(kRows);
    QVERIFY(vt != nullptr);
    const QByteArray frame = frameOf(fullUpdate(*vt));

    QBENCHMARK {
        protocol::FrameDecoder decoder;
        decoder.feed(frame);
        auto decoded = decoder.next();
        auto message = protocol::parseMessage((*decoded)->payload);
        const auto& notification = std::get<protocol::Notification>(*message);
        auto update = protocol::ScreenUpdate::fromJson(notification.params);
        QVERIFY(update.has_value());
    }
}

void BenchScreen::encodeFullScreenBinary()
{
    auto vt = filledTerminal(kRows);
    QVERIFY(vt != nullptr);
    const protocol::ScreenUpdate update = fullUpdate(*vt);

    QBENCHMARK {
        const auto frame = protocol::encodeFrame(protocol::FrameKind::Binary, update.toBinary());
        QVERIFY(frame.has_value());
    }
}

void BenchScreen::decodeFullScreenBinary()
{
    auto vt = filledTerminal(kRows);
    QVERIFY(vt != nullptr);
    const QByteArray frame = *protocol::encodeFrame(protocol::FrameKind::Binary, fullUpdate(*vt).toBinary());

    QBENCHMARK {
        protocol::FrameDecoder decoder;
        decoder.feed(frame);
        auto decoded = decoder.next();
        auto update = protocol::ScreenUpdate::fromBinary((*decoded)->payload);
        QVERIFY(update.has_value());
    }
}

void BenchScreen::readRowsOldest()
{
    // 10k lines of scrollback: the grid-ref path has to walk the page list.
    auto vt = filledTerminal(10000);
    QVERIFY(vt != nullptr);

    QBENCHMARK {
        const auto page = vt->readRows(0, protocol::kMaxReadRows);
        QCOMPARE(page.rows.size(), std::size_t{protocol::kMaxReadRows});
    }
}

void BenchScreen::readRowsNewest()
{
    auto vt = filledTerminal(10000);
    QVERIFY(vt != nullptr);
    const std::uint32_t total = vt->readRows(0, 1).totalRows;

    QBENCHMARK {
        static_cast<void>(vt->readRows(total - protocol::kMaxReadRows, protocol::kMaxReadRows));
    }
}

void BenchScreen::catHundredMegabytes()
{
    // The daemon reads up to 256 KiB per wakeup; under load at most one
    // frame per 16 ms goes out. Here every read produces a frame, which is
    // the worst case, and the frame is also decoded as the client would.
    constexpr qsizetype kTotal = qsizetype{100} * 1024 * 1024;
    constexpr qsizetype kRead = qsizetype{256} * 1024;
    auto vt = daemon::VtTerminal::create(kCols, kRows, {});
    QVERIFY(vt.has_value());
    const QByteArray chunk = mixedOutput(600, 7);
    daemon::ScreenDamage damage;
    protocol::ScreenUpdate update;
    qint64 writeNs = 0;
    qint64 frameNs = 0;
    qint64 binaryNs = 0;
    qint64 frames = 0;
    qint64 bytes = 0;
    qint64 binaryBytes = 0;
    QElapsedTimer timer;

    for (qsizetype written = 0; written < kTotal; written += kRead) {
        timer.start();

        for (qsizetype offset = 0; offset < kRead; offset += chunk.size()) {
            (*vt)->write(chunk);
        }

        writeNs += timer.nsecsElapsed();
        timer.start();
        (*vt)->collectDamage(damage);
        (*vt)->buildUpdate(damage, update);
        damage.clear();
        update.pane = 1;
        const QByteArray frame = frameOf(update);
        auto message = protocol::parseMessage(QByteArrayView(frame).sliced(5));
        auto decoded = protocol::ScreenUpdate::fromJson(std::get<protocol::Notification>(*message).params);
        frameNs += timer.nsecsElapsed();
        QVERIFY(decoded.has_value());
        bytes += frame.size();

        // The same frame through the binary encoding (build excluded).
        timer.start();
        const QByteArray binary = *protocol::encodeFrame(protocol::FrameKind::Binary, update.toBinary());
        const auto binaryDecoded = protocol::ScreenUpdate::fromBinary(QByteArrayView(binary).sliced(5));
        binaryNs += timer.nsecsElapsed();
        QVERIFY(binaryDecoded.has_value());
        binaryBytes += binary.size();
        ++frames;
    }

    qInfo().nospace() << "cat 100 MB: terminal " << writeNs / 1000000 << " ms, " << frames << " frames, " << frameNs / frames / 1000
                      << " us per frame (build+encode+decode), " << bytes / frames << " bytes per frame; binary encode+decode "
                      << binaryNs / frames / 1000 << " us, " << binaryBytes / frames << " bytes per frame";
}

void BenchScreen::plainTextFrame()
{
    // Typical output: a full screen of plain text with an occasional color
    // (ls, compiler logs). Build, encode and decode timed together.
    auto vt = daemon::VtTerminal::create(kCols, kRows, {});
    QVERIFY(vt.has_value());
    std::minstd_rand random(3); // NOLINT(cert-msc32-c,cert-msc51-cpp): the same screen on every run is the point

    for (int line = 0; line < int{kRows}; ++line) {
        QByteArray text;

        while (text.size() < kCols - 20) {
            text += QByteArray(1 + static_cast<int>(random() % 9), static_cast<char>('a' + random() % 26)) + ' ';
        }

        (*vt)->write((line % 7 == 0 ? "\x1b[1;34m" + text + "\x1b[0m" : text) + "\r\n");
    }

    constexpr int kIterations = 50;
    QElapsedTimer timer;
    timer.start();
    qsizetype size = 0;

    for (int i = 0; i < kIterations; ++i) {
        const QByteArray frame = frameOf(fullUpdate(**vt));
        auto message = protocol::parseMessage(QByteArrayView(frame).sliced(5));
        auto decoded = protocol::ScreenUpdate::fromJson(std::get<protocol::Notification>(*message).params);
        QVERIFY(decoded.has_value());
        size = frame.size();
    }

    qInfo().nospace() << "plain 300x80 frame (JSON): " << size << " bytes, " << timer.nsecsElapsed() / kIterations / 1000
                      << " us build+encode+decode";
    timer.start();

    for (int i = 0; i < kIterations; ++i) {
        const QByteArray binary = fullUpdate(**vt).toBinary();
        const auto decoded = protocol::ScreenUpdate::fromBinary(binary);
        QVERIFY(decoded.has_value());
        size = binary.size();
    }

    qInfo().nospace() << "plain 300x80 frame (binary): " << size << " bytes, " << timer.nsecsElapsed() / kIterations / 1000
                      << " us build+encode+decode";
}

QTEST_GUILESS_MAIN(BenchScreen)
#include "bench_screen.moc"
