// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/vt_terminal.h"

#include "build_info.h"
#include "common/logging.h"

#include <ghostty/vt.h>

#include <array>
#include <cstdint>
#include <limits>
#include <span>

namespace matute::daemon {

namespace {

// libghostty strings are byte pointers + length; QByteArrayView accepts
// uint8_t pointers directly, so no cast is needed here.
QString toQString(GhosttyString text)
{
    if (text.ptr == nullptr || text.len == 0) {
        return {};
    }

    return QString::fromUtf8(QByteArrayView(text.ptr, static_cast<qsizetype>(text.len)));
}

// Function pointers are passed to ghostty_terminal_set() as `const void*`.
// Converting a function pointer to an object pointer needs reinterpret_cast;
// libghostty-vt documents this as the way callbacks are installed.
template <typename Fn>
const void* callbackPointer(Fn function)
{
    return reinterpret_cast<const void*>(function); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

} // namespace

struct VtTerminal::Impl {
    VtCallbacks callbacks;
    GhosttyTerminal terminal = nullptr;
    GhosttyFormatter formatter = nullptr;
    QByteArray xtversion = QByteArrayLiteral("matute " MATUTE_VERSION);

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl()
    {
        ghostty_formatter_free(formatter);
        ghostty_terminal_free(terminal);
    }

    // The userdata pointer we registered is always an Impl.
    static Impl& from(void* userdata)
    {
        return *static_cast<Impl*>(userdata);
    }

    static void onWritePty(GhosttyTerminal /*terminal*/, void* userdata, const uint8_t* data, size_t len)
    {
        Impl& self = from(userdata);

        if (self.callbacks.writeToPty && data != nullptr && len > 0) {
            self.callbacks.writeToPty(QByteArrayView(data, static_cast<qsizetype>(len)));
        }
    }

    static void onBell(GhosttyTerminal /*terminal*/, void* userdata)
    {
        Impl& self = from(userdata);

        if (self.callbacks.bell) {
            self.callbacks.bell();
        }
    }

    static void onTitleChanged(GhosttyTerminal /*terminal*/, void* userdata)
    {
        Impl& self = from(userdata);

        if (self.callbacks.titleChanged) {
            self.callbacks.titleChanged();
        }
    }

    static void onPwdChanged(GhosttyTerminal /*terminal*/, void* userdata)
    {
        Impl& self = from(userdata);

        if (self.callbacks.pwdChanged) {
            self.callbacks.pwdChanged();
        }
    }

    static GhosttyString onXtversion(GhosttyTerminal /*terminal*/, void* userdata)
    {
        const Impl& self = from(userdata);

        return GhosttyString{
            reinterpret_cast<const uint8_t*>(self.xtversion.constData()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
            static_cast<size_t>(self.xtversion.size()),
        };
    }

    static void onDesktopNotification(
        GhosttyTerminal /*terminal*/,
        void* userdata,
        const GhosttyTerminalDesktopNotification* notification
    )
    {
        Impl& self = from(userdata);

        if (self.callbacks.desktopNotification && notification != nullptr) {
            self.callbacks.desktopNotification(toQString(notification->title), toQString(notification->body));
        }
    }

    // OSC 52 (and similar) writes: forward the first text representation.
    static void onClipboardWrite(GhosttyTerminal /*terminal*/, void* userdata, const GhosttyClipboardWrite* write)
    {
        Impl& self = from(userdata);
        GhosttyClipboardWriteReply reply = GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
        reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_UNSUPPORTED;

        if (write == nullptr) {
            return;
        }

        if (self.callbacks.clipboardWrite && write->contents_len > 0 && write->contents != nullptr) {
            const auto contents = std::span(write->contents, write->contents_len);

            for (const GhosttyClipboardContent& content : contents) {
                if (toQString(content.mime).startsWith(QLatin1String("text/"))) {
                    const bool primary = write->location != GHOSTTY_CLIPBOARD_LOCATION_STANDARD;
                    self.callbacks.clipboardWrite(primary, toQString(content.data));
                    reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_SUCCESS;
                    break;
                }
            }
        }

        if (write->reply != nullptr) {
            write->reply(write, &reply);
        }
    }

    static void onProgramStatus(GhosttyTerminal /*terminal*/, void* userdata, const GhosttyTerminalProgramStatus* report)
    {
        Impl& self = from(userdata);

        if (!self.callbacks.programStatus || report == nullptr) {
            return;
        }

        ProgramStatusReport out;

        switch (report->state) {
        case GHOSTTY_PROGRAM_STATUS_STATE_IDLE:
            out.state = ProgramStatusReport::State::Idle;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_WORKING:
            out.state = ProgramStatusReport::State::Working;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_DONE:
            out.state = ProgramStatusReport::State::Done;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_BLOCKED:
            out.state = ProgramStatusReport::State::Blocked;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_ERROR:
            out.state = ProgramStatusReport::State::Error;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_CLEAR:
            out.state = ProgramStatusReport::State::Clear;
            break;
        default:
            return;
        }

        out.id = toQString(report->id);
        out.app = toQString(report->app);
        out.message = toQString(report->message);
        self.callbacks.programStatus(out);
    }

    static void onSemanticPrompt(GhosttyTerminal /*terminal*/, void* userdata, const GhosttyTerminalSemanticPrompt* event)
    {
        Impl& self = from(userdata);

        if (self.callbacks.promptStart && event != nullptr && event->kind == GHOSTTY_SEMANTIC_PROMPT_PROMPT_START
            && event->prompt_kind == GHOSTTY_SEMANTIC_PROMPT_PROMPT_PRIMARY) {
            self.callbacks.promptStart();
        }
    }

    static void onRenderHold(GhosttyTerminal /*terminal*/, void* userdata, bool held)
    {
        Impl& self = from(userdata);

        if (self.callbacks.renderHold) {
            self.callbacks.renderHold(held);
        }
    }

    static void onReset(GhosttyTerminal /*terminal*/, void* userdata)
    {
        Impl& self = from(userdata);

        if (self.callbacks.fullReset) {
            self.callbacks.fullReset();
        }
    }

    static bool onWriter(void* userdata, const uint8_t* data, size_t len)
    {
        static_cast<QByteArray*>(userdata)->append(QByteArrayView(data, static_cast<qsizetype>(len)));
        return true;
    }

    // Runs the formatter into a byte array.
    [[nodiscard]] QByteArray format() const
    {
        QByteArray out;
        GhosttyWriter writer{};
        writer.write = &Impl::onWriter;
        writer.userdata = &out;

        if (ghostty_formatter_format(formatter, writer) != GHOSTTY_SUCCESS) {
            qCWarning(lcDaemon) << "formatter failed";
        }

        return out;
    }

    bool setOption(GhosttyTerminalOption option, const void* value) const
    {
        const GhosttyResult result = ghostty_terminal_set(terminal, option, value);

        if (result != GHOSTTY_SUCCESS) {
            qCWarning(lcDaemon) << "ghostty_terminal_set failed for option" << static_cast<int>(option) << "result" << static_cast<int>(result);
            return false;
        }

        return true;
    }

    template <typename T>
    T get(GhosttyTerminalData data, T fallback) const
    {
        T value = fallback;

        if (ghostty_terminal_get(terminal, data, &value) != GHOSTTY_SUCCESS) {
            return fallback;
        }

        return value;
    }

    [[nodiscard]] bool modeEnabled(GhosttyMode mode) const
    {
        GhosttyTerminalModeConfig config{};
        config.mode = mode;

        if (ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_MODE, &config) != GHOSTTY_SUCCESS) {
            return false;
        }

        return config.value;
    }
};

VtTerminal::VtTerminal(VtCallbacks callbacks)
    : m_impl(std::make_unique<Impl>())
{
    m_impl->callbacks = std::move(callbacks);
}

VtTerminal::~VtTerminal() = default;

std::expected<std::unique_ptr<VtTerminal>, QString> VtTerminal::create(
    std::uint16_t cols,
    std::uint16_t rows,
    VtCallbacks callbacks
)
{
    // make_unique can't reach the private constructor.
    std::unique_ptr<VtTerminal> vt(new VtTerminal(std::move(callbacks)));
    Impl& impl = *vt->m_impl;

    if (ghostty_terminal_new(nullptr, &impl.terminal, cols, rows) != GHOSTTY_SUCCESS) {
        return std::unexpected(QStringLiteral("ghostty_terminal_new failed"));
    }

    // Scrollback: 10k lines. The byte limit defaults to only 10,000 bytes, so lift it.
    const std::size_t maxLines = kDefaultScrollbackLines;
    const std::size_t maxBytes = std::numeric_limits<std::size_t>::max();

    // Images (Kitty graphics) are out of scope for v1; 0 disables the protocol.
    const std::uint64_t imageLimit = 0;

    const QByteArray terminfo = QByteArrayLiteral("xterm-256color");

    const GhosttyString terminfoName{
        reinterpret_cast<const uint8_t*>(terminfo.constData()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
        static_cast<size_t>(terminfo.size()),
    };

    const bool ok = impl.setOption(GHOSTTY_TERMINAL_OPT_USERDATA, &impl)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, &maxLines)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &maxBytes)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &imageLimit)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_TERMINFO_NAME, &terminfoName)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_WRITE_PTY, callbackPointer(&Impl::onWritePty))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_BELL, callbackPointer(&Impl::onBell))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_TITLE_CHANGED, callbackPointer(&Impl::onTitleChanged))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_PWD_CHANGED, callbackPointer(&Impl::onPwdChanged))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_XTVERSION, callbackPointer(&Impl::onXtversion))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_DESKTOP_NOTIFICATION, callbackPointer(&Impl::onDesktopNotification))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE, callbackPointer(&Impl::onClipboardWrite))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_PROGRAM_STATUS, callbackPointer(&Impl::onProgramStatus))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_SEMANTIC_PROMPT, callbackPointer(&Impl::onSemanticPrompt))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_RENDER_HOLD, callbackPointer(&Impl::onRenderHold))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_RESET, callbackPointer(&Impl::onReset));

    // OSC 52 reads are denied by never installing GHOSTTY_TERMINAL_OPT_CLIPBOARD_READ.

    if (!ok) {
        return std::unexpected(QStringLiteral("configuring the terminal failed"));
    }

    if (ghostty_formatter_terminal_new(nullptr, &impl.formatter, impl.terminal) != GHOSTTY_SUCCESS) {
        return std::unexpected(QStringLiteral("ghostty_formatter_terminal_new failed"));
    }

    const bool unwrap = true;
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap);
    return vt;
}

void VtTerminal::write(QByteArrayView bytes)
{
    if (bytes.isEmpty()) {
        return;
    }

    ghostty_terminal_vt_write(
        m_impl->terminal,
        reinterpret_cast<const uint8_t*>(bytes.data()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
        static_cast<size_t>(bytes.size())
    );
}

bool VtTerminal::resize(std::uint16_t cols, std::uint16_t rows, std::uint32_t cellWidth, std::uint32_t cellHeight)
{
    if (cols == 0 || rows == 0) {
        return false;
    }

    return ghostty_terminal_resize(m_impl->terminal, cols, rows, cellWidth, cellHeight) == GHOSTTY_SUCCESS;
}

std::uint16_t VtTerminal::cols() const
{
    return m_impl->get<std::uint16_t>(GHOSTTY_TERMINAL_DATA_COLS, 0);
}

std::uint16_t VtTerminal::rows() const
{
    return m_impl->get<std::uint16_t>(GHOSTTY_TERMINAL_DATA_ROWS, 0);
}

QString VtTerminal::title() const
{
    return toQString(m_impl->get<GhosttyString>(GHOSTTY_TERMINAL_DATA_TITLE, GhosttyString{}));
}

QString VtTerminal::rawPwd() const
{
    return toQString(m_impl->get<GhosttyString>(GHOSTTY_TERMINAL_DATA_PWD, GhosttyString{}));
}

QString VtTerminal::plainText(bool includeScrollback) const
{
    if (includeScrollback) {
        ghostty_formatter_set(m_impl->formatter, GHOSTTY_FORMATTER_OPT_SELECTION, nullptr);
        return QString::fromUtf8(m_impl->format());
    }

    // Select the viewport: top-left to bottom-right cell.
    const std::uint16_t width = cols();
    const std::uint16_t height = rows();
    GhosttyPoint topLeft{};
    topLeft.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    topLeft.value.coordinate = GhosttyPointCoordinate{0, 0};
    GhosttyPoint bottomRight{};
    bottomRight.tag = GHOSTTY_POINT_TAG_VIEWPORT;

    bottomRight.value.coordinate = GhosttyPointCoordinate{
        static_cast<std::uint16_t>(width - 1),
        static_cast<std::uint32_t>(height - 1),
    };

    GhosttySelection selection{};

    if (width == 0 || height == 0
        || ghostty_terminal_grid_ref(m_impl->terminal, topLeft, &selection.start) != GHOSTTY_SUCCESS
        || ghostty_terminal_grid_ref(m_impl->terminal, bottomRight, &selection.end) != GHOSTTY_SUCCESS) {
        return {};
    }

    ghostty_formatter_set(m_impl->formatter, GHOSTTY_FORMATTER_OPT_SELECTION, &selection);
    QString text = QString::fromUtf8(m_impl->format());
    ghostty_formatter_set(m_impl->formatter, GHOSTTY_FORMATTER_OPT_SELECTION, nullptr);
    return text;
}

QByteArray VtTerminal::encodeFocus(bool focused) const
{
    if (!m_impl->modeEnabled(GHOSTTY_MODE_FOCUS_EVENT)) {
        return {};
    }

    std::array<uint8_t, 16> buffer{};
    size_t written = 0;
    const GhosttyFocusEvent event = focused ? GHOSTTY_FOCUS_GAINED : GHOSTTY_FOCUS_LOST;

    if (ghostty_focus_encode(event, buffer.data(), buffer.size(), &written) != GHOSTTY_SUCCESS) {
        return {};
    }

    return QByteArray(QByteArrayView(buffer.data(), static_cast<qsizetype>(written)));
}

} // namespace matute::daemon
