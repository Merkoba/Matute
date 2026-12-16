// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Arbitrary bytes from a socket must never crash, hang or allocate without
// bound: frame decoding, JSON-RPC parsing and the param/layout/screen validators.

#include "protocol/frame.h"
#include "protocol/layout.h"
#include "protocol/params.h"
#include "protocol/rpc.h"
#include "protocol/screen.h"

#include <QByteArrayView>

#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace {

using namespace matute::protocol;

// Runs every validator a handler might apply to params.
void exerciseParams(const QJsonObject& params)
{
    static_cast<void>(requireId(params, QLatin1StringView("pane")));
    static_cast<void>(requireInt(params, QLatin1StringView("cols"), 1, 4096));
    static_cast<void>(optionalInt(params, QLatin1StringView("cell_width"), 0, 1024));
    static_cast<void>(requireString(params, QLatin1StringView("text"), 1024 * 1024));
    static_cast<void>(optionalBool(params, QLatin1StringView("scrollback"), false));
    static_cast<void>(layoutFromJson(params));
    static_cast<void>(layoutNodeFromJson(params.value(QLatin1String("root")).toObject()));

    // Screen contents and input events (protocol/screen.h).
    static_cast<void>(ScreenUpdate::fromJson(params));
    static_cast<void>(RowsPage::fromJson(params, 80));
    static_cast<void>(TerminalTheme::fromJson(params.value(QLatin1String("theme")).toObject()));
    static_cast<void>(KeyInput::fromJson(params));
    static_cast<void>(TextInput::fromJson(params, false));
    static_cast<void>(TextInput::fromJson(params, true));
    static_cast<void>(MouseInput::fromJson(params));
    static_cast<void>(FocusInput::fromJson(params));
    static_cast<void>(ReadRowsRequest::fromJson(params));
    static_cast<void>(SelectionRequest::fromJson(params));
    static_cast<void>(CellRequest::fromJson(params));
    static_cast<void>(Hyperlink::fromJson(params));

    // A decoded search result must encode back to something that decodes
    // to the same matches.
    if (const auto result = SearchResult::fromJson(params)) {
        const auto again = SearchResult::fromJson(result->toJson());

        if (!again || !(*again == *result)) {
            std::abort();
        }
    }

    // Decoded runs are iterated by the client renderer.
    if (auto update = ScreenUpdate::fromJson(params)) {
        for (const Line& line : update->lines) {
            for (const Run& run : line.runs) {
                static_cast<void>(run.cells());
            }
        }
    }
}

// Binary frames: the screen update decoder, and re-encoding what it accepts.
void handleBinary(QByteArrayView payload)
{
    auto update = ScreenUpdate::fromBinary(payload);

    if (update && !ScreenUpdate::fromBinary(update->toBinary())) {
        // Anything accepted must survive its own encoding.
        __builtin_trap();
    }
}

void handlePayload(QByteArrayView payload)
{
    auto message = parseMessage(payload);

    if (!message) {
        return;
    }

    if (const auto* request = std::get_if<Request>(&*message)) {
        exerciseParams(request->params);
    } else if (const auto* notification = std::get_if<Notification>(&*message)) {
        exerciseParams(notification->params);
    } else if (const auto* response = std::get_if<Response>(&*message); response != nullptr && response->outcome) {
        exerciseParams(response->outcome->toObject());
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const QByteArrayView input(data, static_cast<qsizetype>(size));

    // The payload on its own, as one JSON message and as a binary one.
    handlePayload(input);
    handleBinary(input);

    // The same bytes as a stream, fed in uneven chunks like socket reads.
    FrameDecoder decoder;
    qsizetype offset = 0;
    qsizetype chunk = 1;

    while (offset < input.size()) {
        const qsizetype length = std::min(chunk, input.size() - offset);
        decoder.feed(input.sliced(offset, length));
        offset += length;
        chunk = chunk * 3 + 1;

        for (;;) {
            auto frame = decoder.next();

            if (!frame || !*frame) {
                break;
            }

            if ((*frame)->kind == FrameKind::Binary) {
                handleBinary((*frame)->payload);
            } else {
                handlePayload((*frame)->payload);
            }
        }
    }

    return 0;
}
