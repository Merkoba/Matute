// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/config_file.h"

#include <QPlainTextEdit>
#include <QPointF>
#include <QRgb>
#include <QSyntaxHighlighter>
#include <QTextBlock>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QTimer;

namespace matute::client {

class CompletionList;

// One completion choice: what the list shows (in the editor's font, which
// falls back to the bundled Nerd Font symbols) and what replaces the typed
// text.
struct CompletionItem {
    QString label;
    QString insert;
};

// The choices for the text being typed: they replace [start, cursor).
struct Completion {
    int start = 0;
    std::vector<CompletionItem> items;
};

// Asked after each edit, and on Ctrl+Space (`explicitly`): the choices at a
// cursor position of the text, or nullopt for none.
using CompletionProvider = std::function<std::optional<Completion>(const QString& text, int position, bool explicitly)>;

// TOML syntax colors: comments, [table] headers, keys, strings, numbers
// and booleans. Multi-line strings and arrays continue across lines (block
// state), so array lines aren't mistaken for keys.
class TomlHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TomlHighlighter)

public:
    explicit TomlHighlighter(QTextDocument* document);
    ~TomlHighlighter() override;

protected:
    void highlightBlock(const QString& text) override;
};

// The theme color of a problem's severity: red errors, amber warnings,
// muted hints.
QRgb severityColor(config::Severity severity);

// A plain-text code editor for settings files: monospace text on the
// terminal background, a line number gutter with a colored dot on lines
// that have problems, the problems underlined (red errors, amber warnings,
// dotted hints) with their message as a tooltip, and the current line
// highlighted. With a completion provider, a list of choices opens under the
// cursor while typing where it has some (Ctrl+Space asks for it): Up/Down
// pick, Enter or Tab (or a click) inserts, Escape closes.
class CodeEditor : public QPlainTextEdit {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(CodeEditor)

public:
    explicit CodeEditor(QWidget* parent = nullptr);
    ~CodeEditor() override;

    void setDiagnostics(std::vector<config::Diagnostic> diagnostics);
    [[nodiscard]] const std::vector<config::Diagnostic>& diagnostics() const { return m_diagnostics; }

    // The diagnostic under a character position (the most severe), or null.
    [[nodiscard]] const config::Diagnostic* diagnosticAt(int position) const;

    // Character range [start, end) a diagnostic marks.
    [[nodiscard]] std::pair<int, int> range(const config::Diagnostic& diagnostic) const;

    // Moves the cursor to a 1-based line and column and shows it.
    void goTo(int line, int column = 1);

    // Comments out the lines the cursor or selection touches ("# " at their
    // common indentation), or uncomments them if every non-blank one is a
    // comment already, like VS Code's Ctrl+/. One undo step.
    void toggleComment();

    // Line commands, like VS Code's, on the lines the cursor or selection
    // touches. Each is one undo step; the editing ones do nothing in a
    // read-only editor.

    // Removes the lines; the cursor keeps its column on the line that takes
    // their place (Ctrl+Shift+K).
    void deleteLines();

    // Swaps the lines with the one above (direction -1) or below (+1),
    // keeping the selection on them (Alt+Up / Alt+Down).
    void moveLines(int direction);

    // Copies the lines above (direction -1, the selection stays on the upper
    // copy) or below (+1, the selection goes to the lower copy)
    // (Alt+Shift+Up / Alt+Shift+Down).
    void duplicateLines(int direction);

    // Copies (or cuts) the lines whole, marked as whole lines: pasting them
    // with nothing selected puts them above the cursor's line instead of
    // inside it. Ctrl+C / Ctrl+X / Shift+Delete with nothing selected.
    void copyLines(bool cut);

    // Where findText looks from.
    enum class FindStep {
        // The selection's start, so typing more keeps the same match.
        FromSelection,
        // After the selection (Enter, F3).
        Next,
        // Before the selection, backwards (Shift+Enter, Shift+F3).
        Previous,
    };

    // Selects a match of text (ignoring case), wrapping around either end.
    // False, leaving the cursor alone, if there is none.
    bool findText(const QString& text, FindStep step);

    void setCompletionProvider(CompletionProvider provider);

    // The open completion list's choices and the highlighted one (tests);
    // empty when it is closed.
    [[nodiscard]] std::vector<CompletionItem> completionItems();
    [[nodiscard]] int completionIndex();

    // Inserts a choice of the open list, closing it (Enter, Tab, a click).
    void acceptCompletion(int index);

    // Paints the gutter (called by its widget).
    void paintGutter(QPaintEvent* event);
    [[nodiscard]] int gutterWidth() const;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;
    void insertFromMimeData(const QMimeData* source) override;

private:
    // The first and last lines the cursor or selection touches; a selection
    // ending at the start of a line doesn't take that line.
    [[nodiscard]] std::pair<QTextBlock, QTextBlock> selectedLines() const;

    // Handles the line command keys; false for any other key.
    bool lineCommandKey(QKeyEvent* event);

    void updateGutterWidth();
    void updateGutter(const QRect& rect, int dy);
    void updateSelections();

    // Asks the provider again for the cursor's position: opens, refilters
    // or closes the list. `explicitly`: Ctrl+Space.
    void refreshCompletion(bool explicitly);
    void closeCompletion();

    // Asks for the choices once typing (or erasing, or moving) pauses, so a
    // run of keys costs one search, not one each; flushCompletion does a
    // pending one now, for a key or a caller that needs the list as it
    // should be.
    void scheduleCompletion(bool explicitly);
    void flushCompletion();

    QWidget* m_gutter;
    TomlHighlighter* m_highlighter;
    std::vector<config::Diagnostic> m_diagnostics;

    CompletionProvider m_completionProvider;
    CompletionList* m_completion;
    int m_completionStart = 0;

    // Opened with Ctrl+Space: stays open with nothing typed yet.
    bool m_completionExplicit = false;

    // The pending refresh (scheduleCompletion) and how it was asked for.
    QTimer* m_completionTimer;
    bool m_pendingExplicit = false;

    // Where the pointer last really was during a drag (viewport and global
    // coordinates), for the auto-scroll ticks (see mouseMoveEvent).
    QPointF m_dragPosition;
    QPointF m_dragGlobalPosition;
};

} // namespace matute::client
