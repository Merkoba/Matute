// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>

namespace matute::daemon {

// OSC 7501 program status, reduced to what Matute uses.
struct ProgramStatusReport {
    enum class State {
        Idle,
        Working,
        Done,
        Blocked,
        Error,
        Clear,
    };

    State state = State::Idle;

    // Empty for the root record (the program itself).
    QString id;
    QString app;
    QString message;
};

// Effects the terminal reports while processing output. Every callback runs
// synchronously inside write(); they must only record state and never call
// back into the terminal.
struct VtCallbacks {
    // Replies to queries (DSR, DA, DECRQM, ...) and encoded input, for the PTY.
    std::function<void(QByteArrayView)> writeToPty;
    std::function<void()> titleChanged;
    std::function<void()> pwdChanged;
    std::function<void()> bell;
    std::function<void(QString title, QString body)> desktopNotification;
    std::function<void(bool primary, QString text)> clipboardWrite;
    std::function<void(const ProgramStatusReport&)> programStatus;

    // OSC 133 prompt start: a new shell prompt is being drawn.
    std::function<void()> promptStart;

    // Synchronized output (mode 2026) started (true) or ended (false).
    std::function<void(bool)> renderHold;

    // Full reset (RIS): title and pwd were cleared.
    std::function<void()> fullReset;
};

// The single wrapper around libghostty-vt. Nothing else in Matute includes
// <ghostty/vt.h>. Not copyable or movable: the library holds a pointer to it.
class VtTerminal {
public:
    static constexpr std::size_t kDefaultScrollbackLines = 10000;

    static std::expected<std::unique_ptr<VtTerminal>, QString> create(
        std::uint16_t cols,
        std::uint16_t rows,
        VtCallbacks callbacks
    );

    ~VtTerminal();
    VtTerminal(const VtTerminal&) = delete;
    VtTerminal& operator=(const VtTerminal&) = delete;
    VtTerminal(VtTerminal&&) = delete;
    VtTerminal& operator=(VtTerminal&&) = delete;

    // Feeds PTY output through the parser.
    void write(QByteArrayView bytes);

    // Resizes the grid (reflows the primary screen). Cell sizes in pixels.
    bool resize(std::uint16_t cols, std::uint16_t rows, std::uint32_t cellWidth, std::uint32_t cellHeight);

    [[nodiscard]] std::uint16_t cols() const;
    [[nodiscard]] std::uint16_t rows() const;

    // Title from OSC 0/2, empty if unset.
    [[nodiscard]] QString title() const;

    // Raw pwd as reported by the shell (usually a file:// URI from OSC 7).
    [[nodiscard]] QString rawPwd() const;

    // Plain text of the viewport, or of the whole screen including scrollback,
    // trailing whitespace trimmed.
    [[nodiscard]] QString plainText(bool includeScrollback) const;

    // Bytes for the PTY that encode a focus change, if the program enabled
    // focus reporting (mode 1004); empty otherwise.
    [[nodiscard]] QByteArray encodeFocus(bool focused) const;

private:
    struct Impl;

    explicit VtTerminal(VtCallbacks callbacks);

    std::unique_ptr<Impl> m_impl;
};

} // namespace matute::daemon
