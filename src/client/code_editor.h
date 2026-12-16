// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/config_file.h"

#include <QPlainTextEdit>
#include <QPointF>
#include <QSyntaxHighlighter>

#include <vector>

namespace matute::client {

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

// A plain-text code editor for settings files: monospace text on the
// terminal background, a line number gutter with a colored dot on lines
// that have problems, the problems underlined (red errors, amber warnings,
// dotted hints) with their message as a tooltip, and the current line
// highlighted.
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

    // Paints the gutter (called by its widget).
    void paintGutter(QPaintEvent* event);
    [[nodiscard]] int gutterWidth() const;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

private:
    void updateGutterWidth();
    void updateGutter(const QRect& rect, int dy);
    void updateSelections();

    QWidget* m_gutter;
    TomlHighlighter* m_highlighter;
    std::vector<config::Diagnostic> m_diagnostics;

    // Where the pointer last really was during a drag (viewport and global
    // coordinates), for the auto-scroll ticks (see mouseMoveEvent).
    QPointF m_dragPosition;
    QPointF m_dragGlobalPosition;
};

} // namespace matute::client
