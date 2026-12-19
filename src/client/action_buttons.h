// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QWidget>

class QAbstractButton;

namespace matute::client {

class IconButton;

// The window's action buttons, as icon buttons: Go Back, New Tab, Split
// Down, Split Right and, set a little apart, Command Palette. They sit right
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

    // The New Tab button (the layout picker opens below it).
    [[nodiscard]] QAbstractButton* newTabButton() const;

Q_SIGNALS:
    void newTabClicked();
    void goBackClicked();
    void splitRightClicked();
    void splitDownClicked();
    void commandPaletteClicked();

    // Middle clicks on the split buttons: the new pane goes left / above.
    void splitLeftClicked();
    void splitUpClicked();

private:
    IconButton* m_newTab;
    IconButton* m_goBack;
    IconButton* m_splitRight;
    IconButton* m_splitDown;
    IconButton* m_palette;
    bool m_goBackAttention = false;
};

} // namespace matute::client
