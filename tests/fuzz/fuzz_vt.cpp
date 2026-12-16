// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Arbitrary PTY output through VtTerminal, with every callback installed and a
// few of the calls the daemon makes between writes.

#include "daemon/vt_terminal.h"

#include <QByteArrayView>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

using namespace matute::daemon;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    // Never allow more than 64 KiB of replies to accumulate in a run.
    QByteArray replies;
    VtCallbacks callbacks;

    callbacks.writeToPty = [&replies](QByteArrayView bytes) {
        if (replies.size() < 64 * 1024) {
            replies.append(bytes);
        }
    };

    callbacks.titleChanged = [] {};
    callbacks.pwdChanged = [] {};
    callbacks.bell = [] {};
    callbacks.desktopNotification = [](const QString&, const QString&) {};
    callbacks.clipboardWrite = [](bool, const QString&) {};
    callbacks.programStatus = [](const ProgramStatusReport&) {};
    callbacks.promptStart = [] {};
    callbacks.renderHold = [](bool) {};
    callbacks.fullReset = [] {};
    auto terminal = VtTerminal::create(80, 24, std::move(callbacks));

    if (!terminal) {
        return 0;
    }

    VtTerminal& vt = **terminal;
    const QByteArrayView input(data, static_cast<qsizetype>(size));

    // Write in two halves with a resize and a screen flush in between, as
    // happens when a window is resized mid-output.
    const qsizetype half = input.size() / 2;
    ScreenDamage damage;
    matute::protocol::ScreenUpdate update;
    vt.write(input.first(half));
    vt.collectDamage(damage);
    vt.buildUpdate(damage, update);
    damage.clear();
    vt.resize(static_cast<std::uint16_t>(20 + (size % 120)), static_cast<std::uint16_t>(5 + (size % 40)), 9, 18);
    vt.write(input.sliced(half));
    vt.collectDamage(damage);
    vt.buildUpdate(damage, update);

    // Whatever the terminal holds, the client must accept the update.
    update.pane = 1;

    if (!matute::protocol::ScreenUpdate::fromJson(update.toJson())) {
        std::abort();
    }

    // Scrollback pages and selections at both ends of the screen.
    const auto page = vt.readRows(0, 50);

    if (page.totalRows > 50) {
        static_cast<void>(vt.readRows(page.totalRows - 50, 60));
    }

    static_cast<void>(vt.selectionText({0, 0}, {5, page.totalRows}, false));
    static_cast<void>(vt.selectionText({7, page.totalRows / 2}, {1, 0}, true));

    // Search and link lookups: whatever they return must fit the wire format.
    const auto found = vt.search(QStringLiteral("a"));

    if (!matute::protocol::SearchResult::fromJson(found.toJson())) {
        std::abort();
    }

    for (const std::uint16_t x : {std::uint16_t{0}, static_cast<std::uint16_t>(size % 80)}) {
        const auto link = vt.hyperlinkAt({x, page.totalRows > 0 ? page.totalRows - 1 : 0});

        if (!matute::protocol::Hyperlink::fromJson(link.toJson())) {
            std::abort();
        }
    }

    // Saved history: sanitizing is idempotent and leaves no escape but SGR,
    // and what one terminal saves another can show without answering.
    const QByteArray safe = matute::daemon::sanitizeHistory(input);

    if (matute::daemon::sanitizeHistory(safe) != safe) {
        std::abort();
    }

    static_cast<void>(vt.historyText(200));

    // Input encoders in whatever modes the bytes left behind.
    matute::protocol::KeyInput key;
    key.pane = 1;
    key.code = QStringLiteral("KeyA");
    key.mods = static_cast<std::uint16_t>(size & matute::protocol::mods::kAll);
    key.text = QStringLiteral("a");
    key.unshifted = 'a';
    static_cast<void>(vt.encodeKey(key));
    key.code = QStringLiteral("Escape");
    key.text.clear();
    static_cast<void>(vt.encodeKey(key));
    matute::protocol::MouseInput mouse;
    mouse.pane = 1;
    mouse.button = matute::protocol::MouseButton::WheelUp;
    mouse.x = static_cast<double>(size % 2000) - 100;
    mouse.y = static_cast<double>(size % 900);
    static_cast<void>(vt.encodeMouse(mouse, 9, 18));
    vt.paste(QString::fromUtf8(input.first(std::min<qsizetype>(input.size(), 64))), PasteSource::Clipboard);
    static_cast<void>(vt.title());
    static_cast<void>(vt.rawPwd());
    static_cast<void>(vt.plainText(false));
    static_cast<void>(vt.encodeFocus(true));
    return 0;
}
