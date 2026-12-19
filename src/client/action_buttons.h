// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QWidget>

#include <vector>

class QAbstractButton;
class QHBoxLayout;

namespace matute::client {

class IconButton;

// One of the user's own buttons (interface.buttons) as it shows.
struct CustomButton {
    // The icon: a Symbols Nerd Font character (symbol) or a letter.
    QString glyph;
    bool symbol = true;

    // The tooltip: what a click runs, the shortcut of an action, and an
    // optional second line (what a middle click does).
    QString name;
    QString shortcut;
    QString hint;
};

// The window's action buttons, as icon buttons: Go Back, New Tab and, set a
// little apart, Command Palette, then the settings' buttons
// (setCustomButtons: Split Down and Split Right by default). They sit right
// of the main menu button: in the title bar, or with interface.titlebar off
// at the top of the sidebar. MainWindow connects both sets and keeps them in
// the same state; only one of the two shows.
class ActionButtons : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ActionButtons)

public:
    explicit ActionButtons(QWidget* parent = nullptr);
    ~ActionButtons() override;

    // Tooltips again with the current keys (after keybindings change).
    void refreshShortcuts();

    // Dims the Go Back button while there is no tab to go back to (a single
    // tab, or a filter showing no other one).
    void setGoBackEnabled(bool enabled);
    [[nodiscard]] bool goBackEnabled() const;

    // Go Back leads to a pane asking for attention next: the button takes
    // the attention color and its tooltip says so.
    void setGoBackAttention(bool attention);
    [[nodiscard]] bool goBackAttention() const { return m_goBackAttention; }

    // The user's buttons, after the built-in ones (replaces the previous
    // set). A click emits customClicked with the button's index here.
    void setCustomButtons(const std::vector<CustomButton>& buttons);
    [[nodiscard]] const std::vector<IconButton*>& customButtons() const { return m_custom; }

    // The New Tab button (the layout picker opens below it).
    [[nodiscard]] QAbstractButton* newTabButton() const;

Q_SIGNALS:
    void newTabClicked();
    void goBackClicked();
    void commandPaletteClicked();

    // A click, or a middle click, on the custom button at this index.
    void customClicked(int index);
    void customMiddleClicked(int index);

private:
    IconButton* m_newTab;
    IconButton* m_goBack;
    IconButton* m_palette;
    QHBoxLayout* m_customRow;
    std::vector<IconButton*> m_custom;
    bool m_goBackAttention = false;
};

} // namespace matute::client
