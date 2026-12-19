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

// Extra room before the Command Palette button, and between it and the
// settings' buttons, setting the groups apart.
constexpr int kPaletteGap = 6;

// The buttons are as tall as the menu button next to them.
constexpr int kButtonSize = 28;

} // namespace

ActionButtons::ActionButtons(QWidget* parent)
    : QWidget(parent)
    , m_newTab(new IconButton(Icon::Plus, this))
    , m_goBack(new IconButton(Icon::GoBack, this))
    , m_palette(new IconButton(Icon::Palette, this))
    , m_customRow(new QHBoxLayout())
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(kButtonGap);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    for (IconButton* button : std::initializer_list<IconButton*>{m_goBack, m_newTab, m_palette}) {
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
    layout->addSpacing(kPaletteGap);
    layout->addWidget(m_palette);
    m_customRow->setContentsMargins(0, 0, 0, 0);
    m_customRow->setSpacing(kButtonGap);
    layout->addLayout(m_customRow);
    refreshShortcuts();
    connect(m_newTab, &QAbstractButton::clicked, this, &ActionButtons::newTabClicked);
    connect(m_goBack, &QAbstractButton::clicked, this, &ActionButtons::goBackClicked);
    connect(m_palette, &QAbstractButton::clicked, this, &ActionButtons::commandPaletteClicked);
}

ActionButtons::~ActionButtons() = default;

void ActionButtons::refreshShortcuts()
{
    m_newTab->setAction(QStringLiteral("New Tab"), shortcutText(Action::NewTab));
    const QString goBackHint = m_goBackAttention ? QStringLiteral("To the agent that is waiting for you") : QStringLiteral("To the tab used before; click again to go further back");
    m_goBack->setAction(QStringLiteral("Go Back"), shortcutText(Action::GoBack), goBackHint);
    m_palette->setAction(QStringLiteral("Command Palette"), shortcutText(Action::CommandPalette), QStringLiteral("Every action, tab and layout"));
}

void ActionButtons::setCustomButtons(const std::vector<CustomButton>& buttons)
{
    for (IconButton* button : m_custom) {
        m_customRow->removeWidget(button);
        button->hide();
        button->deleteLater();
    }

    m_custom.clear();

    m_customRow->setContentsMargins(buttons.empty() ? 0 : kPaletteGap, 0, 0, 0);

    for (std::size_t i = 0; i < buttons.size(); ++i) {
        const CustomButton& custom = buttons.at(i);
        auto* button = new IconButton(Icon::Palette, this);
        button->setFixedSize(kButtonSize, kButtonSize);
        button->setGlyph(custom.glyph, custom.symbol);
        button->setAction(custom.name, custom.shortcut, custom.hint);
        m_customRow->addWidget(button);
        m_custom.push_back(button);

        connect(button, &QAbstractButton::clicked, this, [this, index = static_cast<int>(i)] {
            Q_EMIT customClicked(index);
        });

        connect(button, &IconButton::middleClicked, this, [this, index = static_cast<int>(i)] {
            Q_EMIT customMiddleClicked(index);
        });
    }

    // The owners size themselves around sizeHint() right away (the sidebar's
    // minimum width), before the layout would get to it.
    layout()->activate();
    updateGeometry();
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
