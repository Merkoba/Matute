// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/code_editor.h"
#include "config/schema.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QTabBar;
class QTimer;

namespace matute::client {

class IconButton;
class SettingsStore;
class TextButton;

// A card over the top-right corner of the terminals saying the settings
// file has a problem (errors: not applied; warnings: lines ignored), with
// "Open Settings" and a close button. MainWindow shows it after the file is
// read, unless the settings window is open.
class SettingsBanner : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SettingsBanner)

public:
    explicit SettingsBanner(QWidget* parent);
    ~SettingsBanner() override;

    // The message for the store's state, empty if there is nothing to say.
    // applied: settings from this file (or an earlier one) are in effect,
    // i.e. a rejected file keeps "previous" rather than "default" settings.
    static QString messageFor(const SettingsStore& store, bool applied);

    void setMessage(const QString& message, bool error);
    [[nodiscard]] QString message() const;

    // Keeps it in the top-right corner of its parent.
    void reposition();

Q_SIGNALS:
    void openRequested();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel* m_text;
    bool m_error = false;
};

// The settings window (main menu or Action::Settings), a separate top-level
// window so the terminals stay visible while settings change live. Two tabs:
//
//   My Settings  the user's config.toml as text. It is checked as you type
//                (problems underlined; the list below, with fixes for typos,
//                opens from the bar's Problems button or a refused Save); Ctrl+/ comments lines in and out. Save refuses a file with errors; with warnings
//                (unknown settings) the first Save explains and a second
//                one saves anyway. Saving applies the settings at once.
//   Reference    every setting with its documentation and default,
//                generated (never stale), read-only and searchable. "Copy to
//                My Settings" (Ctrl+Enter) adds the setting under the cursor
//                to the user's file under its table, or jumps to it if the
//                file sets it already.
//
// Ctrl+F searches the tab that is shown, each has its own search field;
// Enter / F3 find the next match, Shift+Enter / Shift+F3 the previous one,
// Escape closes the search and leaves the caret at the match.
//
// Changes to the file from outside (another editor) are picked up; unsaved
// edits are never overwritten without asking.
class SettingsWindow : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SettingsWindow)

public:
    explicit SettingsWindow(SettingsStore& store, QWidget* parent = nullptr);
    ~SettingsWindow() override;

    // Shows My Settings, at a 1-based line if given.
    void showFile(int line = 0, int column = 1);
    void showReference();

    // Save (Ctrl+S); true if the file was written.
    bool save();

    // Reference: copies the setting under the cursor (Ctrl+Enter); true if
    // it was added or found.
    bool copyCurrentSetting();

    // Replaces the problem under the cursor (or the selected one) with its
    // suggested fix (Ctrl+.); true if there was one.
    bool applyFix();

    // Checks the text now instead of after the typing pause.
    void revalidate();

    [[nodiscard]] CodeEditor& fileEditor() const { return *m_editor; }
    [[nodiscard]] CodeEditor& referenceView() const { return *m_reference; }
    [[nodiscard]] QLineEdit& fileSearch() const { return *m_fileSearch; }
    [[nodiscard]] QLineEdit& referenceSearch() const { return *m_search; }
    [[nodiscard]] QListWidget& problemList() const { return *m_problems; }

    // Shows or hides the problem list (the bar's Problems button).
    void setProblemsShown(bool shown);
    [[nodiscard]] QString statusText() const;
    [[nodiscard]] bool isReferenceShown() const;
    [[nodiscard]] bool hasUnsavedChanges() const;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildFileBar(QWidget* bar);
    void buildReferenceBar(QWidget* bar);

    // Loads the store's text into the editor (the new-file template if none).
    void loadFromStore();

    // The file on disk changed (or was saved).
    void onFileReloaded();

    // The problem list and status line after a check.
    void updateProblems();
    void updateProblemsToggle();
    void updateStatus();
    void updateFixButton();
    void updateCopyButton();
    void refreshReference();
    void setStatus(const QString& text, QRgb color);

    // Search in the shown tab's text with its search field (wrapping).
    // Ctrl+F first when the field is empty and the step is Next/Previous (F3).
    void findInShownTab(CodeEditor::FindStep step);

    // Ctrl+F: focuses the shown tab's search field, filled with the
    // editor's selection if it is on one line.
    void startSearch();

    [[nodiscard]] const config::ReferenceEntry* referenceEntryAtCursor() const;

    SettingsStore& m_store;
    QTabBar* m_tabs;
    QLabel* m_path;
    QStackedWidget* m_pages;
    CodeEditor* m_editor;
    QLineEdit* m_fileSearch;
    QListWidget* m_problems;
    TextButton* m_problemsToggle;
    QLabel* m_status;
    TextButton* m_fix;
    TextButton* m_reload;
    TextButton* m_revert;
    TextButton* m_save;
    CodeEditor* m_reference;
    QLineEdit* m_search;
    QLabel* m_referenceStatus;
    TextButton* m_copy;
    QTimer* m_checkTimer;

    // The text last loaded from or saved to disk.
    QString m_baseline;

    // The generated reference shown, with its line -> setting entries.
    config::Reference m_generated;

    // The problem list is open (closed by default; it only shows on request).
    bool m_problemsShown = false;

    // Save was pressed once with warnings; the next press saves anyway.
    bool m_confirmWarnings = false;

    // A transient message (after Save, Copy, Fix) shown until the next edit.
    QString m_message;
    QRgb m_messageColor = 0;
};

} // namespace matute::client
