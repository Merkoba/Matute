// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QLineEdit;

namespace matute::client {

class IconButton;

// The find bar of one pane (Action::Find): a small card in the pane's top
// right corner with the text to find, "3 of 17", and buttons for the
// previous and next match. It only asks; TerminalView searches (pane.search),
// highlights and scrolls. In the field, Enter goes to the previous match
// (up, toward older output, where a search from the prompt looks), Shift+Enter
// or Down to the next, Escape closes.
class FindBar : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(FindBar)

public:
    explicit FindBar(QWidget* parent = nullptr);
    ~FindBar() override;

    [[nodiscard]] QString text() const;
    void setText(const QString& text);

    // Focuses the field with its text selected, ready to be replaced.
    void focusField();

    // What the count label says: `current` is 1-based (0: none selected),
    // `total` every match there is, `shown` how many of them can be stepped
    // through (fewer than total in a huge scrollback).
    void setCount(int current, int total, int shown);

    // Says why nothing can be found instead of a count (the daemon is from
    // before pane.search); stays until the next setCount().
    void setProblem(const QString& text);

    // The count label's text (tests).
    [[nodiscard]] QString countText() const;

    [[nodiscard]] QLineEdit* field() const { return m_field; }

Q_SIGNALS:
    void textChanged(const QString& text);

    // Go to another match: backward is up, toward older output.
    void stepRequested(bool backward);

    void closeRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QLineEdit* m_field;
    QLabel* m_count;
    IconButton* m_previous;
    IconButton* m_next;
};

} // namespace matute::client
