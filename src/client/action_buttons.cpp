// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/action_buttons.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/key_bindings.h"
#include "client/tab_badge.h"
#include "client/theme.h"
#include "config/tab_symbols.h"

#include <QBoxLayout>

#include <optional>

namespace matute::client {

namespace {

// Space between the buttons.
constexpr int kButtonGap = 2;

// The buttons are as tall as the menu button next to them.
constexpr int kButtonSize = 28;

// The action a command runs, or nullopt for a layout or a shell command.
std::optional<Action> actionOf(const config::ButtonCommand& command)
{
    if (command.kind != config::ButtonKind::Action) {
        return std::nullopt;
    }

    const config::ActionSpec* spec = config::findAction(command.command);
    return spec != nullptr ? std::optional{spec->action} : std::nullopt;
}

// A command as a tooltip names it: the action's label, "New Tab: dev", or
// the shell command.
QString describe(const config::ButtonCommand& command)
{
    if (const std::optional<Action> action = actionOf(command)) {
        return config::actionSpec(*action).label;
    }

    return command.kind == config::ButtonKind::Layout ? QStringLiteral("New Tab: %1").arg(command.command) : buttonCommandLabel(command.command);
}

} // namespace

QString buttonCommandLabel(const QString& command)
{
    constexpr qsizetype kLongest = 80;
    QString line = command.simplified();

    if (line.size() > kLongest) {
        line = line.left(kLongest - 1) + QStringLiteral("…");
    }

    return line;
}

ActionButtons::ActionButtons(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(kButtonGap);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setButtons(theme::settings().buttons);
}

ActionButtons::~ActionButtons() = default;

void ActionButtons::setButtons(const std::vector<config::ButtonDefinition>& buttons)
{
    for (IconButton* button : m_buttons) {
        layout()->removeWidget(button);
        button->hide();
        button->deleteLater();
    }

    m_buttons.clear();
    m_definitions = buttons;

    for (std::size_t i = 0; i < m_definitions.size(); ++i) {
        // The settings only keep buttons whose icon shows; a dot all the same.
        const std::optional<TabBadge> badge = iconBadge(config::parseTabSymbol(m_definitions.at(i).icon).value_or(QString()));

        // The line icon is never drawn: the glyph takes its place.
        auto* button = new IconButton(Icon::Plus, this);
        button->setFixedSize(kButtonSize, kButtonSize);
        button->setGlyph(badge ? badge->text : QStringLiteral("·"), badge && badge->symbol);

        // Qt hands a disabled widget's mouse events to its parent: without
        // this, clicks on a dimmed Go Back reach the title bar, where a
        // double-click maximizes the window and a drag moves it.
        button->setAttribute(Qt::WA_NoMousePropagation);

        layout()->addWidget(button);
        m_buttons.push_back(button);

        connect(button, &QAbstractButton::clicked, this, [this, index = static_cast<int>(i)] {
            Q_EMIT clicked(index);
        });

        connect(button, &IconButton::middleClicked, this, [this, index = static_cast<int>(i)] {
            Q_EMIT middleClicked(index);
        });
    }

    refreshButtons();

    // The owners size themselves around sizeHint() right away (the sidebar's
    // minimum width), before the layout would get to it.
    layout()->activate();
    updateGeometry();
}

void ActionButtons::refreshShortcuts()
{
    refreshButtons();
}

void ActionButtons::refreshButtons()
{
    for (std::size_t i = 0; i < m_buttons.size(); ++i) {
        const config::ButtonDefinition& definition = m_definitions.at(i);
        IconButton* button = m_buttons.at(i);
        const std::optional<Action> action = actionOf(definition.click());
        const bool goBack = action == Action::GoBack;
        button->setEnabled(!goBack || m_goBackEnabled);
        button->setTint(goBack && m_goBackAttention ? std::optional{theme::kStateAttention} : std::nullopt);

        // The tooltip's second line: what the button of some actions is
        // for, and what a middle click runs.
        QStringList hints;

        if (goBack) {
            hints.append(m_goBackAttention ? QStringLiteral("To the agent that is waiting for you") : QStringLiteral("To the tab used before; click again to go further back"));
        } else if (action == Action::CommandPalette) {
            hints.append(QStringLiteral("Every action, tab and layout"));
        }

        if (definition.middle) {
            hints.append(QStringLiteral("Middle-click: %1").arg(describe(*definition.middle)));
        }

        button->setAction(describe(definition.click()), action ? shortcutText(*action) : QString(), hints.join(QStringLiteral(" \u00b7 ")));
    }
}

void ActionButtons::setGoBackEnabled(bool enabled)
{
    if (m_goBackEnabled != enabled) {
        m_goBackEnabled = enabled;
        refreshButtons();
    }
}

void ActionButtons::setGoBackAttention(bool attention)
{
    if (m_goBackAttention != attention) {
        m_goBackAttention = attention;
        refreshButtons();
    }
}

QAbstractButton* ActionButtons::newTabButton() const
{
    for (std::size_t i = 0; i < m_buttons.size(); ++i) {
        if (actionOf(m_definitions.at(i).click()) == Action::NewTab) {
            return m_buttons.at(i);
        }
    }

    return nullptr;
}

} // namespace matute::client
