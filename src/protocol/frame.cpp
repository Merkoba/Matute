// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/frame.h"

namespace matute::protocol {

namespace {

// kFrameLengthSize as a signed size, for arithmetic on QByteArray offsets.
constexpr qsizetype kHeaderBytes = 4;
static_assert(static_cast<std::size_t>(kHeaderBytes) == kFrameLengthSize);

} // namespace

QString describe(FrameError error)
{
    switch (error) {
    case FrameError::Empty:
        return QStringLiteral("frame with zero length");
    case FrameError::TooLarge:
        return QStringLiteral("frame exceeds the maximum size");
    case FrameError::UnknownKind:
        return QStringLiteral("frame of unknown kind");
    }

    return QStringLiteral("unknown frame error");
}

std::expected<QByteArray, FrameError> encodeFrame(FrameKind kind, QByteArrayView payload)
{
    const auto payloadSize = static_cast<std::size_t>(payload.size());

    if (payloadSize + 1 > kMaxFrameSize) {
        return std::unexpected(FrameError::TooLarge);
    }

    const auto length = static_cast<std::uint32_t>(payloadSize + 1);
    QByteArray out;
    out.reserve(kHeaderBytes + 1 + payload.size());
    out.append(static_cast<char>((length >> 24U) & 0xFFU));
    out.append(static_cast<char>((length >> 16U) & 0xFFU));
    out.append(static_cast<char>((length >> 8U) & 0xFFU));
    out.append(static_cast<char>(length & 0xFFU));
    out.append(static_cast<char>(kind));
    out.append(payload);
    return out;
}

void FrameDecoder::feed(QByteArrayView data)
{
    if (m_error || data.isEmpty()) {
        return;
    }

    compact();
    m_buffer.append(data);
}

std::expected<std::optional<Frame>, FrameError> FrameDecoder::next()
{
    if (m_error) {
        return std::unexpected(*m_error);
    }

    const qsizetype available = m_buffer.size() - m_offset;

    if (available < kHeaderBytes) {
        return std::nullopt;
    }

    // Big-endian u32, read byte by byte (no casts of the buffer itself).
    std::uint32_t length = 0;

    for (qsizetype i = 0; i < kHeaderBytes; ++i) {
        length = (length << 8U) | static_cast<std::uint8_t>(m_buffer.at(m_offset + i));
    }

    if (length == 0) {
        m_error = FrameError::Empty;
        return std::unexpected(*m_error);
    }

    if (length > kMaxFrameSize) {
        m_error = FrameError::TooLarge;
        return std::unexpected(*m_error);
    }

    const qsizetype total = kHeaderBytes + static_cast<qsizetype>(length);

    if (available < total) {
        return std::nullopt;
    }

    const auto kindByte = static_cast<std::uint8_t>(m_buffer.at(m_offset + kHeaderBytes));

    if (kindByte != static_cast<std::uint8_t>(FrameKind::Json) && kindByte != static_cast<std::uint8_t>(FrameKind::Binary)) {
        m_error = FrameError::UnknownKind;
        return std::unexpected(*m_error);
    }

    Frame frame;
    frame.kind = static_cast<FrameKind>(kindByte);

    frame.payload = m_buffer.mid(
        m_offset + kHeaderBytes + 1,
        static_cast<qsizetype>(length) - 1
    );

    m_offset += total;

    if (m_offset == m_buffer.size()) {
        m_buffer.clear();
        m_offset = 0;
    }

    return frame;
}

// Drops consumed bytes once they make up a large part of the buffer, so the
// buffer doesn't grow with the total amount of traffic.
void FrameDecoder::compact()
{
    if (m_offset > 0 && (m_offset >= qsizetype{64} * 1024 || m_offset * 2 >= m_buffer.size())) {
        m_buffer.remove(0, m_offset);
        m_offset = 0;
    }
}

} // namespace matute::protocol
