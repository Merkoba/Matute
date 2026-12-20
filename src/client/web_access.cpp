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
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace matute::client {

namespace {

constexpr int kCardWidth = 440;

// The code's side in logical pixels: large enough to scan off a screen
// from arm's length, small enough to leave the card its text.
constexpr int kQrSide = 236;

// Light modules a scanner wants on every side of the code.
constexpr int kQuietZone = 4;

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

// How a tailscale command went: its standard output on its own (the serve
// configuration, when that was asked for) and everything it printed.
struct TailscaleAnswer {
    bool ok = false;
    bool timedOut = false;
    QByteArray output;
    QByteArray said;
};

// Runs tailscale without blocking and calls done once: when it finished,
// could not be started, or was killed for taking longer than timeoutMs.
// Nothing is called if context is destroyed first.
void runTailscale(QObject* context, const QStringList& arguments, int timeoutMs, const std::function<void(const TailscaleAnswer&)>& done)
{
    auto* process = new QProcess(context);
    const auto answered = std::make_shared<bool>(false);

    const auto finish = [process, answered, done](bool ok, bool timedOut) {
        if (*answered) {
            return;
        }

        *answered = true;
        TailscaleAnswer answer;
        answer.ok = ok;
        answer.timedOut = timedOut;
        answer.output = process->readAllStandardOutput();
        answer.said = answer.output + process->readAllStandardError();
        process->deleteLater();
        done(answer);
    };

    QObject::connect(process, &QProcess::finished, context, [finish](int exitCode, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && exitCode == 0, false);
    });

    // Only a process that never started ends without `finished`.
    QObject::connect(process, &QProcess::errorOccurred, context, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finish(false, false);
        }
    });

    QTimer::singleShot(timeoutMs, process, [process, finish] {
        finish(false, true);
        process->kill();
    });

    process->start(ctl::tailscaleProgram(), arguments, QIODevice::ReadOnly);
}

// Removes forwards one after the other, stopping at the first that fails.
void removeForwards(QObject* context, std::vector<ctl::ServeForward> forwards, const std::function<void(const std::optional<QString>&)>& done)
{
    if (forwards.empty()) {
        done(std::nullopt);
        return;
    }

    const ctl::ServeForward next = forwards.back();
    forwards.pop_back();

    runTailscale(context, ctl::serveStopArguments(next), ctl::kServeChangeTimeoutMs, [context, forwards, done](const TailscaleAnswer& stopped) {
        if (!stopped.ok) {
            done(ctl::tailscaleFailure(stopped.said, stopped.timedOut));
            return;
        }

        removeForwards(context, forwards, done);
    });
}

// A column for extra content under the card's message.
QVBoxLayout* contentColumn(Overlay* dialog)
{
    auto* content = new QWidget();
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 12, 0, 0);
    column->setSpacing(8);
    dialog->addContent(content);
    return column;
}

// What Tailscale said the last time, in the terminal font: it may hold an
// address to open or a command to run.
void addProblem(QVBoxLayout* column, const WebAccess& access)
{
    column->addWidget(codeLabel(access.problem));
    column->addSpacing(6);
}

Overlay::Button closeButton(bool accept)
{
    return Overlay::Button{.label = QStringLiteral("Close"), .cancel = true, .accept = accept};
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

Overlay* createWebAccessDialog(QWidget* window, const WebAccess& access, const WebAccessActions& actions)
{
    auto* dialog = new Overlay(window);
    dialog->setCardWidth(kCardWidth);
    dialog->setTitle(QStringLiteral("Web Access"));
    const Overlay::Button turnOff{.label = QStringLiteral("Turn Off"), .run = actions.turnOff};
    const bool problem = !access.problem.isEmpty();

    if (!access.enabled) {
        dialog->setMessage(QStringLiteral(
            "The web client is off.\n\n"
            "Turned on, Matute serves a page on this computer that shows your panes and lets you type into them, "
            "for checking on things from a phone or another computer. It asks for an access token, and reaches "
            "other devices only through your Tailscale network."
        ));

        if (problem) {
            addProblem(contentColumn(dialog), access);
        }

        dialog->setButtons({
            closeButton(false),
            Overlay::Button{.label = QStringLiteral("Turn On"), .kind = TextButton::Kind::Primary, .run = actions.turnOn, .accept = true},
        });

        return dialog;
    }

    if (access.token.isEmpty()) {
        dialog->setMessage(QStringLiteral("The access token could not be read:\n%1").arg(access.tokenError));
        dialog->setButtons({turnOff, closeButton(true)});
        return dialog;
    }

    QVBoxLayout* column = contentColumn(dialog);

    if (problem) {
        addProblem(column, access);
    }

    if (!access.address) {
        // Served, but only here: one button changes that, if Tailscale is
        // there to ask.
        const QString here = QStringLiteral("The page is served on this computer only (127.0.0.1:%1).\n\n").arg(access.port);

        const QString how = access.tailscale
            ? QStringLiteral(
                  "Put on Tailscale runs `%1`, which gives the page an address that only devices signed in to "
                  "your Tailscale network can open."
              ).arg(ctl::tailscaleCommandLine(ctl::serveStartArguments(access.port)))
            : QStringLiteral(
                  "To open it on your other devices, install Tailscale (tailscale.com) on this computer and on "
                  "them, then check again."
              );

        dialog->setMessage(here + how);
        column->addWidget(label(QStringLiteral("Access token"), theme::kUiSmallPx + 1, QFont::Normal, theme::kTextMuted), 0, Qt::AlignHCenter);
        column->addWidget(codeLabel(access.token));

        const Overlay::Button next = access.tailscale
            ? Overlay::Button{.label = QStringLiteral("Put on Tailscale"), .kind = TextButton::Kind::Primary, .run = actions.share, .accept = true}
            : Overlay::Button{.label = QStringLiteral("Check Again"), .run = actions.checkAgain};

        dialog->setButtons({turnOff, next, closeButton(!access.tailscale)});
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

    // Short enough for one line of the card, and set apart from Copy Link.
    const QString reach = access.readOnly
        ? QStringLiteral("Read only: anyone with the token can read your panes.")
        : QStringLiteral("Anyone with the token can type into your panes.");

    QLabel* note = label(reach, theme::kUiSmallPx + 1, QFont::Normal, theme::kTextMuted);
    note->setAlignment(Qt::AlignCenter);
    column->addSpacing(10);
    column->addWidget(note);
    dialog->setButtons({turnOff, closeButton(true)});
    return dialog;
}

Overlay* createWebAccessBusyDialog(QWidget* window, const QString& message)
{
    auto* dialog = new Overlay(window);
    dialog->setCardWidth(kCardWidth);
    dialog->setTitle(QStringLiteral("Web Access"));
    dialog->setMessage(message);
    dialog->setButtons({closeButton(true)});
    return dialog;
}

void findTailnetAddress(QObject* context, int port, const std::function<void(std::optional<QString>)>& done)
{
    if (ctl::tailscaleProgram().isEmpty()) {
        done(std::nullopt);
        return;
    }

    runTailscale(context, ctl::serveStatusArguments(), ctl::kServeStatusTimeoutMs, [port, done](const TailscaleAnswer& status) {
        done(status.ok ? ctl::servedAddress(status.output, port) : std::nullopt);
    });
}

void putOnTailnet(QObject* context, int port, const std::function<void(const std::expected<QString, QString>&)>& done)
{
    if (ctl::tailscaleProgram().isEmpty()) {
        done(std::unexpected(QStringLiteral("Tailscale isn't installed on this computer (the `tailscale` command wasn't found).")));
        return;
    }

    // The same steps as ctl::startServing: look first, so that the page is
    // never made public, a page that is there already isn't put there again
    // and nothing else is replaced.
    runTailscale(context, ctl::serveStatusArguments(), ctl::kServeStatusTimeoutMs, [context, port, done](const TailscaleAnswer& before) {
        if (!before.ok) {
            done(std::unexpected(ctl::tailscaleFailure(before.said, before.timedOut)));
            return;
        }

        if (const auto site = ctl::funnelSite(before.output, port)) {
            done(std::unexpected(ctl::funnelMessage(*site)));
            return;
        }

        if (const auto address = ctl::servedAddress(before.output, port)) {
            done(*address);
            return;
        }

        if (ctl::serveRootTaken(before.output, port)) {
            done(std::unexpected(ctl::serveRootTakenMessage(port)));
            return;
        }

        runTailscale(context, ctl::serveStartArguments(port), ctl::kServeChangeTimeoutMs, [context, port, done](const TailscaleAnswer& started) {
            if (!started.ok) {
                done(std::unexpected(ctl::tailscaleFailure(started.said, started.timedOut)));
                return;
            }

            findTailnetAddress(context, port, [done](const std::optional<QString>& address) {
                if (address) {
                    done(*address);
                } else {
                    done(std::unexpected(QStringLiteral("Tailscale took the command but doesn't list the page: see `tailscale serve status`.")));
                }
            });
        });
    });
}

void takeOffTailnet(QObject* context, int port, const std::function<void(const std::optional<QString>&)>& done)
{
    // Nothing forwards anywhere without Tailscale.
    if (ctl::tailscaleProgram().isEmpty()) {
        done(std::nullopt);
        return;
    }

    runTailscale(context, ctl::serveStatusArguments(), ctl::kServeStatusTimeoutMs, [context, port, done](const TailscaleAnswer& status) {
        if (!status.ok) {
            done(ctl::tailscaleFailure(status.said, status.timedOut));
            return;
        }

        removeForwards(context, ctl::serveForwards(status.output, port), done);
    });
}

} // namespace matute::client
