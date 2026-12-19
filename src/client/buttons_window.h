// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/buttons.h"

#include <QWidget>

#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;

namespace matute::client {

class CheckBox;
class Overlay;
class SettingsStore;
class TabIconField;
class TextButton;

// The Buttons window (main menu, command palette): the user's own title bar
// buttons (interface.buttons) without writing them by hand. A list of the
// buttons on the left (New, Move Up / Down, Remove); on the right the
// selected one's icon (a click opens the icon picker) and what it does:
// a Matute command picked from a searchable list (every action, and New Tab
// with each layout), or a shell command typed into the focused pane, with
// or without Enter after it.
// Nothing is written until Save (Ctrl+S), which sets interface.buttons in
// the settings file (config::setSetting) and applies it; Revert goes back
// to the file's buttons, Restore Defaults to the ones Matute starts with.
class ButtonsWindow : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ButtonsWindow)

public:
    explicit ButtonsWindow(SettingsStore& store, QWidget* parent = nullptr);
    ~ButtonsWindow() override;

    // The buttons as edited, and the selected one's row (-1: none).
    [[nodiscard]] const std::vector<config::ButtonDefinition>& buttons() const { return m_buttons; }
    [[nodiscard]] int currentRow() const { return m_current; }
    void setCurrentRow(int row);

    [[nodiscard]] bool hasUnsavedChanges() const { return m_buttons != m_saved; }

    // What the buttons do (tests): add, remove, move the selected one,
    // give it an icon or a command, save.
    void addButton();
    void removeButton();
    void moveButton(int delta);
    void setIcon(const QString& value);
    void setCommand(config::ButtonDefinition::Kind kind, const QString& command);
    void setPressEnter(bool enter);
    bool save();
    void revert();

    // The buttons Matute starts with (Split Down, Split Right) in place of
    // the edited ones; like any edit, written by Save.
    void restoreDefaults();

    // The icon picker over the window, for the selected button.
    Overlay* openIconPicker(bool animate = true);

    [[nodiscard]] QListWidget& list() const { return *m_list; }
    [[nodiscard]] QListWidget& commandList() const { return *m_commands; }
    [[nodiscard]] QLineEdit& commandFilter() const { return *m_filter; }
    [[nodiscard]] QLineEdit& shellField() const { return *m_shell; }
    [[nodiscard]] CheckBox& enterBox() const { return *m_enter; }
    [[nodiscard]] QString status() const;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    QWidget* buildSidePanel();
    QWidget* buildEditor();
    QWidget* buildBar();

    [[nodiscard]] config::ButtonDefinition* current();

    // The file's buttons again (dropping any edits).
    void loadFromStore();
    void onFileReloaded();

    // Shows the model: the list, the selected button's fields, the status.
    void refresh();

    // The Matute commands matching the filter field, the button's own selected.
    void fillCommands();

    // Why the buttons can't be saved as they are, or empty.
    [[nodiscard]] QString problem() const;

    SettingsStore& m_store;
    std::vector<config::ButtonDefinition> m_buttons;

    // The buttons of the file as last loaded or saved.
    std::vector<config::ButtonDefinition> m_saved;

    int m_current = -1;

    // What the last save or load had to say (an error); shown in the bar.
    QString m_message;

    // Set while refresh() writes the widgets, so their signals don't edit.
    bool m_syncing = false;

    QListWidget* m_list;
    TextButton* m_new;
    TextButton* m_remove;
    TextButton* m_moveUp;
    TextButton* m_moveDown;
    QStackedWidget* m_pages;
    TabIconField* m_icon;
    QLabel* m_iconName;
    CheckBox* m_matute;
    CheckBox* m_run;
    QStackedWidget* m_kindPages;
    QLineEdit* m_filter;
    QListWidget* m_commands;
    QLineEdit* m_shell;
    CheckBox* m_enter;
    QLabel* m_status;
    TextButton* m_defaults;
    TextButton* m_revert;
    TextButton* m_save;
};

} // namespace matute::client
