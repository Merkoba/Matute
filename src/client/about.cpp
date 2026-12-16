// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/about.h"

#include "build_info.h"
#include "version.h"
#include "client/overlay.h"
#include "client/theme.h"

#include <QFile>
#include <QGridLayout>
#include <QLabel>
#include <QPlainTextEdit>

#include <array>

namespace matute::client {

namespace {

constexpr int kAboutWidth = 480;
constexpr int kViewerWidth = 640;
constexpr int kViewerHeight = 420;

// License texts per component (resources/licenses/, LICENSE for the GPL).
// Dual-licensed components ship the permissive option Matute uses.
constexpr std::array kQtTexts = {":/licenses/lgpl-3.0.txt", ":/licenses/gpl-3.0.txt"};
constexpr std::array kGhosttyTexts = {":/licenses/libghostty-vt.txt"};
constexpr std::array kHighwayTexts = {":/licenses/highway-bsd-3-clause.txt"};
constexpr std::array kSimdutfTexts = {":/licenses/simdutf-mit.txt"};
constexpr std::array kUucodeTexts = {":/licenses/uucode.txt", ":/licenses/unicode-3.0.txt"};
constexpr std::array kWuffsTexts = {":/licenses/wuffs-mit.txt"};
constexpr std::array kTranslateCTexts = {":/licenses/translate-c-mit.txt"};
constexpr std::array kTomlTexts = {":/licenses/tomlplusplus-mit.txt"};
constexpr std::array kQrTexts = {":/licenses/qrcodegen-mit.txt"};
constexpr std::array kJetBrainsMonoTexts = {":/licenses/jetbrains-mono-ofl.txt"};
constexpr std::array kInterTexts = {":/licenses/inter-ofl.txt"};
constexpr std::array kSymbolsTexts = {":/licenses/symbols-nerd-font.txt", ":/licenses/apache-2.0.txt"};

QLabel* label(const QString& text, int pixelSize, QFont::Weight weight, QRgb color)
{
    auto* widget = new QLabel(text);
    widget->setFont(theme::uiFont(pixelSize, weight));
    widget->setTextFormat(Qt::PlainText);
    widget->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(color).name()));
    return widget;
}

} // namespace

std::span<const ThirdPartyComponent> thirdPartyComponents()
{
    // Matches THIRD_PARTY.md: libghostty-vt's own bundled projects follow it, then toml++, the QR code
    // generator and the bundled fonts.
    static const std::array components = {
        ThirdPartyComponent{QStringLiteral("Qt"), QStringLiteral(QT_VERSION_STR), QStringLiteral("LGPL-3.0-only"), kQtTexts},
        ThirdPartyComponent{QStringLiteral("libghostty-vt"), QStringLiteral("1.0.2"), QStringLiteral("MIT"), kGhosttyTexts},
        ThirdPartyComponent{QStringLiteral("Highway"), QStringLiteral("1.2.0"), QStringLiteral("BSD-3-Clause (or Apache-2.0)"), kHighwayTexts},
        ThirdPartyComponent{QStringLiteral("simdutf"), QStringLiteral("9.0.0"), QStringLiteral("MIT (or Apache-2.0)"), kSimdutfTexts},
        ThirdPartyComponent{QStringLiteral("uucode"), QStringLiteral("0.2.0"), QStringLiteral("MIT and Unicode-3.0"), kUucodeTexts},
        ThirdPartyComponent{QStringLiteral("Wuffs"), QStringLiteral("0.4.0-alpha.10"), QStringLiteral("MIT (or Apache-2.0)"), kWuffsTexts},
        ThirdPartyComponent{QStringLiteral("translate-c"), QStringLiteral("2.0.0"), QStringLiteral("MIT"), kTranslateCTexts},
        ThirdPartyComponent{QStringLiteral("toml++"), QStringLiteral("3.5.1"), QStringLiteral("MIT"), kTomlTexts},
        ThirdPartyComponent{QStringLiteral("QR Code generator"), QStringLiteral("1.8.0"), QStringLiteral("MIT"), kQrTexts},
        ThirdPartyComponent{QStringLiteral("JetBrains Mono"), QStringLiteral("2.304"), QStringLiteral("OFL-1.1"), kJetBrainsMonoTexts},
        ThirdPartyComponent{QStringLiteral("Inter"), QStringLiteral("4.1"), QStringLiteral("OFL-1.1"), kInterTexts},
        ThirdPartyComponent{QStringLiteral("Symbols Nerd Font"), QStringLiteral("3.5.1"), QStringLiteral("MIT and icon set licenses"), kSymbolsTexts},
    };

    return components;
}

QString licenseText(const char* resource)
{
    QFile file(QString::fromLatin1(resource));

    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    return QString::fromUtf8(file.readAll());
}

Overlay* createAboutDialog(QWidget* window, const std::function<void(Overlay*)>& show)
{
    auto* dialog = new Overlay(window);
    dialog->setCardWidth(kAboutWidth);
    dialog->setShowMark(true);
    dialog->setTitle(QStringLiteral("Matute"));
    const QString commit = QStringLiteral(MATUTE_BUILD_COMMIT);

    dialog->setMessage(QStringLiteral("Version %1%2\nCopyright © 2026 Merkoba\nDual licensed under GPLv3 or a commercial license")
                           .arg(QStringLiteral(MATUTE_VERSION), commit.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(commit)));

    // Licenses: one row per component with a View button.
    auto* list = new QWidget();
    auto* grid = new QGridLayout(list);
    grid->setContentsMargins(0, 12, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(2);
    grid->addWidget(label(QStringLiteral("Licenses"), theme::kUiTextPx, QFont::DemiBold, theme::kText), 0, 0, 1, 3);
    int row = 1;

    for (const ThirdPartyComponent& component : thirdPartyComponents()) {
        grid->addWidget(label(QStringLiteral("%1 %2").arg(component.name, component.version), theme::kUiTextPx, QFont::Normal, theme::kText), row, 0);
        grid->addWidget(label(component.license, theme::kUiSmallPx + 1, QFont::Normal, theme::kTextMuted), row, 1);
        auto* view = new TextButton(QStringLiteral("View"), TextButton::Kind::Flat);
        view->setFocusPolicy(Qt::StrongFocus);
        view->setFixedHeight(26);
        grid->addWidget(view, row, 2, Qt::AlignRight);

        QObject::connect(view, &QAbstractButton::clicked, dialog, [dialog, window, component, show] {
            dialog->dismiss();
            show(createLicenseViewer(window, component, show));
        });

        ++row;
    }

    grid->setColumnStretch(1, 1);
    dialog->addContent(list);
    dialog->setButtons({Overlay::Button{.label = QStringLiteral("Close"), .cancel = true, .accept = true}});
    return dialog;
}

Overlay* createLicenseViewer(QWidget* window, const ThirdPartyComponent& component, const std::function<void(Overlay*)>& show)
{
    auto* dialog = new Overlay(window);
    dialog->setCardWidth(kViewerWidth);
    dialog->setTitle(QStringLiteral("%1 %2").arg(component.name, component.version));
    dialog->setMessage(component.license);
    QString text;

    for (const char* resource : component.texts) {
        if (!text.isEmpty()) {
            text += QStringLiteral("\n\n────────────────────────────────────────\n\n");
        }

        text += licenseText(resource);
    }

    auto* viewer = new QPlainTextEdit();
    viewer->setReadOnly(true);
    viewer->setPlainText(text);
    viewer->setFixedHeight(kViewerHeight);
    viewer->setFrameShape(QFrame::NoFrame);
    QFont font = theme::terminalFont();
    font.setPointSize(9);
    viewer->setFont(font);
    viewer->setFocusPolicy(Qt::StrongFocus);

    viewer->setStyleSheet(QStringLiteral("QPlainTextEdit { background: %1; color: %2; border-radius: 6px; padding: 8px; }")
                              .arg(theme::color(theme::kBgTerminal).name(), theme::color(theme::kText).name()));

    dialog->addContent(viewer);

    dialog->setButtons({
        Overlay::Button{
            .label = QStringLiteral("Back"),
            .run =
                [window, show] {
                    show(createAboutDialog(window, show));
                },
        },
        Overlay::Button{.label = QStringLiteral("Close"), .cancel = true, .accept = true},
    });

    return dialog;
}

} // namespace matute::client
