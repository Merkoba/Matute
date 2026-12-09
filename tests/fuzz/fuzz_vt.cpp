// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Arbitrary PTY output through VtTerminal, with every callback installed and a
// few of the calls the daemon makes between writes.

#include "daemon/vt_terminal.h"

#include <QByteArrayView>

#include <cstddef>
#include <cstdint>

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

    // Write in two halves with a resize in between, as happens when a window
    // is resized mid-output.
    const qsizetype half = input.size() / 2;
    vt.write(input.first(half));
    vt.resize(static_cast<std::uint16_t>(20 + (size % 120)), static_cast<std::uint16_t>(5 + (size % 40)), 9, 18);
    vt.write(input.sliced(half));
    static_cast<void>(vt.title());
    static_cast<void>(vt.rawPwd());
    static_cast<void>(vt.plainText(false));
    static_cast<void>(vt.encodeFocus(true));
    return 0;
}
