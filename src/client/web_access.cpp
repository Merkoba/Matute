// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/web_access.h"

#include "client/controls.h"
#include "client/overlay.h"
#include "client/theme.h"
#include "ctl/web_address.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace matute::client {

namespace {

constexpr int kCardWidth = 440;

// The code's side in logical pixels: large enough to scan off a screen
// from arm's length, small enough to leave the card its text.
constexpr int kQrSide = 236;

// Light modules a scanner wants on every side of the code.
constexpr int kQuietZone = 4;

// Tailscale's answer is local and immediate; this only bounds a stuck one.
constexpr int kTailscaleTimeoutMs = 2000;

// How long a Copy button says that it copied.
constexpr int kCopiedMs = 1500;

QLabel* label(const QString& text, int pixelSize, QFont::Weight weight, QRgb color)
{
    auto* widget = new QLabel(text);
    widget->setFont(theme::uiFont(pixelSize, weight));
    widget->setTextFormat(Qt::PlainText);
    widget->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(color).name()));
    return widget;
}

// Text to read off or copy by hand (an address, the token, a command): the
// terminal font, selectable, on the terminal's background.
QLabel* codeLabel(const QString& text)
{
    auto* widget = new QLabel(text);
    QFont font = theme::terminalFont();
    font.setPixelSize(theme::kUiTextPx);
    widget->setFont(font);
    widget->setTextFormat(Qt::PlainText);
    widget->setTextInteractionFlags(Qt::TextSelectableByMouse);
    widget->setWordWrap(true);
    widget->setAlignment(Qt::AlignCenter);

    widget->setStyleSheet(QStringLiteral("QLabel { color: %1; background: %2; border-radius: 6px; padding: 7px 10px; }")
                              .arg(theme::color(theme::kText).name(), theme::color(theme::kBgTerminal).name()));

    return widget;
}

// A button that puts text on the clipboard and says so for a moment.
TextButton* copyButton(const QString& title, const QString& text)
{
    auto* button = new TextButton(title, TextButton::Kind::Normal);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setFixedHeight(30);

    QObject::connect(button, &QAbstractButton::clicked, button, [button, title, text] {
        QGuiApplication::clipboard()->setText(text);
        button->setText(QStringLiteral("Copied"));

        QTimer::singleShot(kCopiedMs, button, [button, title] {
            button->setText(title);
        });
    });

    return button;
}

} // namespace

QrView::QrView(ctl::QrMatrix matrix, QWidget* parent)
    : QWidget(parent)
    , m_matrix(std::move(matrix))
{
    setFixedSize(kQrSide, kQrSide);
}

QrView::~QrView() = default;

void QrView::paintEvent(QPaintEvent* /*event*/)
{
    // Drawn in device pixels: every module the same whole number of them,
    // or a scanner sees uneven bars on a fractionally scaled screen.
    const qreal ratio = devicePixelRatioF();
    const int side = static_cast<int>(std::floor(std::min(width(), height()) * ratio));
    const int modules = m_matrix.size + 2 * kQuietZone;
    const int module = std::max(1, side / modules);
    const int drawn = module * modules;
    const int left = (static_cast<int>(std::floor(width() * ratio)) - drawn) / 2;
    const int top = (static_cast<int>(std::floor(height() * ratio)) - drawn) / 2;
    QPainter painter(this);
    painter.scale(1 / ratio, 1 / ratio);
    painter.fillRect(left, top, drawn, drawn, Qt::white);

    for (int y = 0; y < m_matrix.size; ++y) {
        for (int x = 0; x < m_matrix.size; ++x) {
            if (m_matrix.dark(x, y)) {
                painter.fillRect(left + (x + kQuietZone) * module, top + (y + kQuietZone) * module, module, module, Qt::black);
            }
        }
    }
}

Overlay* createWebAccessDialog(QWidget* window, const WebAccess& access, const std::function<void()>& turnOn, const std::function<void()>& checkAgain)
{
    auto* dialog = new Overlay(window);
    dialog->setCardWidth(kCardWidth);
    dialog->setTitle(QStringLiteral("Web Access"));
    const Overlay::Button close{.label = QStringLiteral("Close"), .cancel = true, .accept = true};

    if (!access.enabled) {
        dialog->setMessage(QStringLiteral(
            "The web client is off.\n\n"
            "Turned on, Matute serves a page on this computer that shows your panes and lets you type into them, "
            "for checking on things from a phone or another computer. It asks for an access token, and reaches "
            "other devices only through your Tailscale network."
        ));

        dialog->setButtons({
            Overlay::Button{.label = QStringLiteral("Close"), .cancel = true},
            Overlay::Button{.label = QStringLiteral("Turn On"), .kind = TextButton::Kind::Primary, .run = turnOn, .accept = true},
        });

        return dialog;
    }

    if (access.token.isEmpty()) {
        dialog->setMessage(QStringLiteral("The access token could not be read:\n%1").arg(access.tokenError));
        dialog->setButtons({close});
        return dialog;
    }

    auto* content = new QWidget();
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 12, 0, 0);
    column->setSpacing(8);
    const QString warning = QStringLiteral("Whoever has the token and can reach the page can type into your panes.");

    if (!access.address) {
        // Served, but only here: what to run to change that.
        const QString command = QStringLiteral("tailscale serve --bg %1").arg(access.port);

        dialog->setMessage(QStringLiteral(
            "The page is served on this computer only, at http://127.0.0.1:%1.\n\n"
            "To open it on your other devices, put it on your Tailscale network with this command, then check again:"
        ).arg(access.port));

        column->addWidget(codeLabel(command));
        column->addWidget(copyButton(QStringLiteral("Copy Command"), command), 0, Qt::AlignHCenter);
        column->addSpacing(6);
        column->addWidget(label(QStringLiteral("Access token"), theme::kUiSmallPx + 1, QFont::Normal, theme::kTextMuted), 0, Qt::AlignHCenter);
        column->addWidget(codeLabel(access.token));
        dialog->addContent(content);

        dialog->setButtons({
            Overlay::Button{.label = QStringLiteral("Check Again"), .run = checkAgain},
            close,
        });

        return dialog;
    }

    // On the tailnet: the link, token included, as a code and as text.
    const QString link = *access.address + QStringLiteral("/#token=") + access.token;
    dialog->setMessage(QStringLiteral("Scan this with a phone on your Tailscale network, or open the address there and enter the token."));

    if (const auto code = ctl::encodeQr(link)) {
        column->addWidget(new QrView(*code), 0, Qt::AlignHCenter);
    }

    column->addWidget(codeLabel(*access.address));
    column->addWidget(label(QStringLiteral("Access token"), theme::kUiSmallPx + 1, QFont::Normal, theme::kTextMuted), 0, Qt::AlignHCenter);
    column->addWidget(codeLabel(access.token));
    column->addWidget(copyButton(QStringLiteral("Copy Link"), link), 0, Qt::AlignHCenter);
    QLabel* note = label(warning, theme::kUiSmallPx + 1, QFont::Normal, theme::kTextMuted);
    note->setWordWrap(true);
    note->setAlignment(Qt::AlignCenter);
    column->addWidget(note);
    dialog->addContent(content);
    dialog->setButtons({close});
    return dialog;
}

void findTailnetAddress(QObject* context, int port, const std::function<void(std::optional<QString>)>& done)
{
    const QString tailscale = QStandardPaths::findExecutable(QStringLiteral("tailscale"));

    if (tailscale.isEmpty()) {
        done(std::nullopt);
        return;
    }

    // Answered once: by the process finishing, failing to start, or the timeout.
    auto* process = new QProcess(context);
    const auto answered = std::make_shared<bool>(false);

    const auto finish = [process, answered, done](const std::optional<QString>& address) {
        if (*answered) {
            return;
        }

        *answered = true;
        process->deleteLater();
        done(address);
    };

    QObject::connect(process, &QProcess::finished, context, [process, port, finish](int exitCode, QProcess::ExitStatus status) {
        const bool ok = status == QProcess::NormalExit && exitCode == 0;
        finish(ok ? ctl::servedAddress(process->readAllStandardOutput(), port) : std::nullopt);
    });

    QObject::connect(process, &QProcess::errorOccurred, context, [finish] {
        finish(std::nullopt);
    });

    QTimer::singleShot(kTailscaleTimeoutMs, process, [process, finish] {
        process->kill();
        finish(std::nullopt);
    });

    process->start(tailscale, {QStringLiteral("serve"), QStringLiteral("status"), QStringLiteral("--json")}, QIODevice::ReadOnly);
}

} // namespace matute::client
