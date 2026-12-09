// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>

namespace matute::protocol {

// Frame layout: u32 big-endian length (kind + payload), u8 kind, payload.
// See docs/protocol.md §2.
enum class FrameKind : std::uint8_t {
    Json = 0x01,
    Binary = 0x02,
};

inline constexpr std::size_t kFrameLengthSize = 4;

// Largest accepted value of the length field (kind byte + payload).
inline constexpr std::size_t kMaxFrameSize = std::size_t{16} * 1024U * 1024U;

enum class FrameError {
    Empty,
    TooLarge,
    UnknownKind,
};

QString describe(FrameError error);

struct Frame {
    FrameKind kind = FrameKind::Json;
    QByteArray payload;
};

// Builds one frame. Fails if the payload would exceed kMaxFrameSize.
std::expected<QByteArray, FrameError> encodeFrame(FrameKind kind, QByteArrayView payload);

// Incremental decoder for a byte stream of frames. Errors are sticky: once the
// stream is invalid it stays invalid and the connection should be dropped.
// Memory use is bounded by one maximum-size frame plus the last fed chunk.
class FrameDecoder {
public:
    // Appends received bytes. Ignored after an error.
    void feed(QByteArrayView data);

    // Returns the next complete frame, std::nullopt if more bytes are needed,
    // or the error that invalidated the stream.
    std::expected<std::optional<Frame>, FrameError> next();

    // Bytes received but not yet returned as frames.
    [[nodiscard]] qsizetype bufferedBytes() const { return m_buffer.size() - m_offset; }

private:
    void compact();

    QByteArray m_buffer;
    qsizetype m_offset = 0;
    std::optional<FrameError> m_error;
};

} // namespace matute::protocol
