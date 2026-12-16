// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/action_buttons.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/key_bindings.h"
#include "client/theme.h"

#include <QBoxLayout>

#include <initializer_list>

namespace matute::client {

namespace {

// Space between the sidebar row's buttons, and between the title bar's.
constexpr int kActionGap = 4;
constexpr int kCompactGap = 2;

// The title bar's buttons are as tall as the menu button next to them.
constexpr int kCompactSize = 28;

} // namespace

ActionButtons::ActionButtons(bool compact, QWidget* parent)
    : QWidget(parent)
    , m_goBack(new IconButton(Icon::GoBack, this))
    , m_splitRight(new IconButton(Icon::SplitRight, this))
    , m_splitDown(new IconButton(Icon::SplitDown, this))
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(compact ? kCompactGap : kActionGap);

    if (compact) {
        m_newTab = new IconButton(Icon::Plus, this);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        for (QAbstractButton* button : std::initializer_list<QAbstractButton*>{m_goBack, m_newTab, m_splitDown, m_splitRight}) {
            button->setFixedSize(kCompactSize, kCompactSize);
        }
    } else {
        // New Tab fills the width; the other three are square.
        auto* newTab = new TextButton(QStringLiteral("New Tab"), TextButton::Kind::Flat, this);
        newTab->setIcon(Icon::Plus);
        newTab->setTextAlignment(Qt::AlignLeft);
        newTab->setFixedHeight(theme::kActionRowHeight);
        newTab->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_newTab = newTab;
    }

    m_goBack->setEnabled(false);

    // Qt hands a disabled widget's mouse events to its parent: without this,
    // clicks on the dimmed Go Back reach the title bar, where a double-click
    // maximizes the window and a drag moves it.
    m_goBack->setAttribute(Qt::WA_NoMousePropagation);

    // Compact: Go Back leads, at the edge where it is easiest to find (in
    // the sidebar's row it already is the first of the icon buttons).
    if (compact) {
        layout->addWidget(m_goBack);
        layout->addWidget(m_newTab);
    } else {
        layout->addWidget(m_newTab);
        layout->addWidget(m_goBack);
    }

    layout->addWidget(m_splitDown);
    layout->addWidget(m_splitRight);
    refreshShortcuts();
    connect(m_newTab, &QAbstractButton::clicked, this, &ActionButtons::newTabClicked);
    connect(m_goBack, &QAbstractButton::clicked, this, &ActionButtons::goBackClicked);
    connect(m_splitRight, &QAbstractButton::clicked, this, &ActionButtons::splitRightClicked);
    connect(m_splitDown, &QAbstractButton::clicked, this, &ActionButtons::splitDownClicked);
    connect(m_splitRight, &IconButton::middleClicked, this, &ActionButtons::splitLeftClicked);
    connect(m_splitDown, &IconButton::middleClicked, this, &ActionButtons::splitUpClicked);
}

ActionButtons::~ActionButtons() = default;

void ActionButtons::refreshShortcuts()
{
    const QString newTab = shortcutText(Action::NewTab);

    // The compact New Tab is an icon button; the labeled one gets the same
    // "Name  Shortcut" tip by hand.
    if (auto* icon = qobject_cast<IconButton*>(m_newTab)) {
        icon->setAction(QStringLiteral("New Tab"), newTab);
    } else {
        const QString muted = theme::color(theme::kTextMuted).name();
        m_newTab->setToolTip(newTab.isEmpty() ? QStringLiteral("New Tab") : QStringLiteral("New Tab  <span style='color:%1'>%2</span>").arg(muted, newTab.toHtmlEscaped()));
    }

    m_goBack->setAction(QStringLiteral("Go Back"), shortcutText(Action::GoBack), QStringLiteral("To the tab used before; click again to go further back"));
    m_splitRight->setAction(QStringLiteral("Split Right"), shortcutText(Action::SplitRight), QStringLiteral("Middle-click: Split Left"));
    m_splitDown->setAction(QStringLiteral("Split Down"), shortcutText(Action::SplitDown), QStringLiteral("Middle-click: Split Up"));
}

void ActionButtons::setGoBackEnabled(bool enabled)
{
    m_goBack->setEnabled(enabled);
}

bool ActionButtons::goBackEnabled() const
{
    return m_goBack->isEnabled();
}

} // namespace matute::client
