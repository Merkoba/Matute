// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/action_buttons.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/key_bindings.h"
#include "client/theme.h"

#include <QBoxLayout>

#include <initializer_list>
#include <optional>

namespace matute::client {

namespace {

// Space between the buttons.
constexpr int kButtonGap = 2;

// Extra room before the Command Palette button, setting it apart from the
// tab and split buttons.
constexpr int kPaletteGap = 6;

// The buttons are as tall as the menu button next to them.
constexpr int kButtonSize = 28;

} // namespace

ActionButtons::ActionButtons(QWidget* parent)
    : QWidget(parent)
    , m_newTab(new IconButton(Icon::Plus, this))
    , m_goBack(new IconButton(Icon::GoBack, this))
    , m_splitRight(new IconButton(Icon::SplitRight, this))
    , m_splitDown(new IconButton(Icon::SplitDown, this))
    , m_palette(new IconButton(Icon::Palette, this))
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(kButtonGap);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    for (IconButton* button : std::initializer_list<IconButton*>{m_goBack, m_newTab, m_splitDown, m_splitRight, m_palette}) {
        button->setFixedSize(kButtonSize, kButtonSize);
    }

    m_goBack->setEnabled(false);

    // Qt hands a disabled widget's mouse events to its parent: without this,
    // clicks on the dimmed Go Back reach the title bar, where a double-click
    // maximizes the window and a drag moves it.
    m_goBack->setAttribute(Qt::WA_NoMousePropagation);

    // Go Back leads, at the edge where it is easiest to find.
    layout->addWidget(m_goBack);
    layout->addWidget(m_newTab);
    layout->addWidget(m_splitDown);
    layout->addWidget(m_splitRight);
    layout->addSpacing(kPaletteGap);
    layout->addWidget(m_palette);
    refreshShortcuts();
    connect(m_newTab, &QAbstractButton::clicked, this, &ActionButtons::newTabClicked);
    connect(m_goBack, &QAbstractButton::clicked, this, &ActionButtons::goBackClicked);
    connect(m_splitRight, &QAbstractButton::clicked, this, &ActionButtons::splitRightClicked);
    connect(m_splitDown, &QAbstractButton::clicked, this, &ActionButtons::splitDownClicked);
    connect(m_splitRight, &IconButton::middleClicked, this, &ActionButtons::splitLeftClicked);
    connect(m_splitDown, &IconButton::middleClicked, this, &ActionButtons::splitUpClicked);
    connect(m_palette, &QAbstractButton::clicked, this, &ActionButtons::commandPaletteClicked);
}

ActionButtons::~ActionButtons() = default;

void ActionButtons::refreshShortcuts()
{
    m_newTab->setAction(QStringLiteral("New Tab"), shortcutText(Action::NewTab));
    const QString goBackHint = m_goBackAttention ? QStringLiteral("To the agent that is waiting for you") : QStringLiteral("To the tab used before; click again to go further back");
    m_goBack->setAction(QStringLiteral("Go Back"), shortcutText(Action::GoBack), goBackHint);
    m_splitRight->setAction(QStringLiteral("Split Right"), shortcutText(Action::SplitRight), QStringLiteral("Middle-click: Split Left"));
    m_splitDown->setAction(QStringLiteral("Split Down"), shortcutText(Action::SplitDown), QStringLiteral("Middle-click: Split Up"));
    m_palette->setAction(QStringLiteral("Command Palette"), shortcutText(Action::CommandPalette), QStringLiteral("Every action, tab and layout"));
}

void ActionButtons::setGoBackEnabled(bool enabled)
{
    m_goBack->setEnabled(enabled);
}

void ActionButtons::setGoBackAttention(bool attention)
{
    if (m_goBackAttention == attention) {
        return;
    }

    m_goBackAttention = attention;
    m_goBack->setTint(attention ? std::optional{theme::kStateAttention} : std::nullopt);
    refreshShortcuts();
}

bool ActionButtons::goBackEnabled() const
{
    return m_goBack->isEnabled();
}

QAbstractButton* ActionButtons::newTabButton() const
{
    return m_newTab;
}

} // namespace matute::client
