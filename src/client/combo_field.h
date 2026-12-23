// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/completion_list.h"
#include "config/combo.h"

#include <QLineEdit>
#include <QStringList>

#include <functional>
#include <vector>

namespace matute::client {

// The choices for a step of a combo being typed: the keywords (run, type,
// layout, wait; inserted with the space that follows them) and the action
// names for its first word, or the layouts (`layoutIds`) after "layout ".
// Those that start with what is typed, then those that only contain it;
// none when the one choice left is what is typed already.
std::vector<CompletionItem> comboCompletionItems(const config::ComboCompletion& completion, const QStringList& layoutIds);

// A field for a combo ("new-subtab => run claude"), completing each step as
// it is typed like the settings editor does: a list of choices under the
// step (Ctrl+Space asks for it), Up/Down pick, Enter or Tab (or a click)
// inserts, Escape closes. An accepted choice is reported with textEdited,
// like typing.
class ComboField : public QLineEdit {
    Q_OBJECT

public:
    // `layouts`: the ids of the layouts there are, asked when needed.
    explicit ComboField(std::function<QStringList()> layouts, QWidget* parent = nullptr);

    // The open list's choices (tests); empty while it is closed.
    [[nodiscard]] std::vector<CompletionItem> completionItems() const;

    // Inserts a choice of the open list.
    void acceptCompletion(int index);

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void refreshCompletion(bool explicitly);
    void closeCompletion();
    [[nodiscard]] bool listVisible() const;

    std::function<QStringList()> m_layouts;

    // A child of the window (made at the first list), so it can reach
    // outside the field.
    CompletionList* m_list = nullptr;

    // Where the text the choice replaces begins.
    int m_start = 0;
};

} // namespace matute::client
